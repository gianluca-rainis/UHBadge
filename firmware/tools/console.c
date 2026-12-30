#include "console.h"
#include "badgeData.h"
#include "ble.h"
#include "contactExchange.h"
#include "crashGuard.h"
#include "json.h"
#include "nfc.h"
#include "sdStructure.h"
#include "settings.h"
#include "storage.h"
#include "textEdit.h"
#include "wifi.h"
#include "wifiNetworks.h"
#include "../ui/eink.h"
#include "../ui/framebuffer.h"
#include "../ui/ui.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CONSOLE_LINE_MAX_LEN 256
#define CONSOLE_FILE_MAX_LEN 16384
#define CONSOLE_CHUNK_LEN 128
#define CONSOLE_BT_SCAN_MS 5000
#define CONSOLE_KEY_MAX_LEN 32
#define CONSOLE_VALUE_MAX_LEN 256
#define CONSOLE_PATH_MAX_LEN 96
#define CONTACT_FILE_EXTENSION ".json"
#define CONSOLE_EINK_CHECKER_SIZE 8

// A full refresh takes ~2.3s: if it ends much earlier, nothing is driving the BUSY pin
#define CONSOLE_EINK_MIN_REFRESH_MS 500

typedef struct {
    const char* name;
    const char* usage;
    void (*run)(char* args);
} Command;

typedef enum {
    ESCAPE_NONE,
    ESCAPE_STARTED,
    ESCAPE_SEQUENCE
} EscapeState;

static char line[CONSOLE_LINE_MAX_LEN];
static size_t lineLen = 0;
static bool lineTooLong = false;
static bool lastWasCarriageReturn = false;
static EscapeState escapeState = ESCAPE_NONE;

static char fileBuf[CONSOLE_FILE_MAX_LEN];
static bool lastRestartByWatchdog = false;

// Splits the next argument from the rest of the line. Quotes allow spaces: "My Network".
static char* nextArgument(char** args) {
    char* start = *args + strspn(*args, " ");

    if (*start == '\0') {
        *args = start;

        return NULL;
    }

    char separator = ' ';

    if (*start == '"') {
        separator = '"';
        start++;
    }

    char* end = strchr(start, separator);

    if (end == NULL) {
        *args = start + strlen(start);

        return start;
    }

    *end = '\0';
    end++;

    if (separator == '"' && *end == ' ') {
        end++;
    }

    *args = end;

    return start;
}

// The rest of the line as a single value: the quotes are needed only for an empty value or for outer spaces.
static char* lastArgument(char** args) {
    char* start = *args + strspn(*args, " ");
    size_t len = strlen(start);

    while (len > 0 && start[len - 1] == ' ') {
        start[--len] = '\0';
    }

    if (len == 0) {
        return NULL;
    }

    if (len >= 2 && start[0] == '"' && start[len - 1] == '"') {
        start[len - 1] = '\0';
        start++;
    }

    return start;
}

// Names of networks and devices and file contents come from outside: control characters could drive the terminal.
static void printSafe(const char* text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = text[i];
        bool isPrintable = (c >= 0x20 && c != 0x7F) || c == '\n' || c == '\t';

        if (c != '\r') {
            putchar(isPrintable ? c : '.');
        }
    }
}

static void printName(const char* name) {
    printSafe(name, strlen(name));
}

static void printUsage(const char* usage) {
    printf("Usage: %s\n", usage);
}

static void setBadgeField(const char* field, const char* value) {
    switch (badgeDataSetField(field, value)) {
        case BADGE_SET_OK:
            printf("OK\n");
            contactExchangeRefreshName();
            uiRequestRedraw(false);
            break;

        case BADGE_SET_UNKNOWN_FIELD:
            printf("Unknown field. Fields: topLeft, topRight, image, firstName, lastName, middleTop, middleBottom, bottom\n");
            break;

        case BADGE_SET_INVALID_VALUE:
            printf("Value too long\n");
            break;

        case BADGE_SET_FILE_ERROR:
            printf("Cannot update %s\n", BADGE_DATA_PATH);
            break;
    }
}

static void runBadge(char* args) {
    BadgeData badge;
    badgeDataLoad(&badge);

    if (!badge.found) {
        printf("Cannot read %s\n", BADGE_DATA_PATH);

        return;
    }

    printf("topLeft: %s\n", badge.topLeft);
    printf("topRight: %s\n", badge.topRight);
    printf("image: %s\n", badge.imagePath);
    printf("firstName: %s\n", badge.firstName);
    printf("lastName: %s\n", badge.lastName);
    printf("middleTop: %s\n", badge.middleTop);
    printf("middleBottom: %s\n", badge.middleBottom);
    printf("bottom: %s\n", badge.bottom);
}

static void runSet(char* args) {
    char* field = nextArgument(&args);
    char* value = lastArgument(&args);

    if (field == NULL || value == NULL) {
        printUsage("set <field> <value>   (\"\" to clear it)");

        return;
    }

    setBadgeField(field, value);
}

static void runSetUsername(char* args) {
    char* name = lastArgument(&args);

    if (name == NULL) {
        printUsage("setUsername <name>");

        return;
    }

    setBadgeField("firstName", name);
}

static void runLs(char* args) {
    static StorageEntry entries[STORAGE_MAX_ENTRIES];
    char* path = lastArgument(&args);
    int count = storageListDir(path != NULL ? path : "/", entries);

    for (int i = 0; i < count; i++) {
        printName(entries[i].name);
        printf("%s\n", entries[i].isDirectory ? "/" : "");
    }

    if (count == 0) {
        printf("Empty or not found\n");
    }
    else if (count == STORAGE_MAX_ENTRIES) {
        printf("(only the first %d are shown)\n", STORAGE_MAX_ENTRIES);
    }
}

static void runCat(char* args) {
    char* path = lastArgument(&args);

    if (path == NULL) {
        printUsage("cat <file>");

        return;
    }

    uint8_t chunk[CONSOLE_CHUNK_LEN];
    uint32_t offset = 0;
    size_t bytesRead = 0;

    do {
        watchdog_update(); // a large file takes a long time on the UART

        if (!storageReadChunk(path, offset, chunk, sizeof(chunk), &bytesRead)) {
            printf("Cannot read %s\n", path);

            return;
        }

        printSafe((const char*)chunk, bytesRead);
        offset += bytesRead;
    } while (bytesRead == sizeof(chunk));

    printf("\n");
}

static void writeFile(const char* path, const char* text) {
    if (!storageWriteTextFile(path, text)) {
        printf("Cannot write %s\n", path);

        return;
    }

    printf("OK\n");
    contactExchangeRefreshName();
    uiRequestRedraw(false);
}

static void runWrite(char* args) {
    char* path = nextArgument(&args);

    if (path == NULL || *args == '\0') {
        printUsage("write <file> <text>   (replaces the whole file)");

        return;
    }

    snprintf(fileBuf, sizeof(fileBuf), "%s\n", args);
    writeFile(path, fileBuf);
}

static void runSetLine(char* args) {
    char* path = nextArgument(&args);
    char* number = nextArgument(&args);
    int target = number != NULL ? atoi(number) : 0;

    if (path == NULL || target < 1) {
        printUsage("setLine <file> <line number> <text>");

        return;
    }

    if (!storageReadEntireTextFile(path, fileBuf, sizeof(fileBuf))) {
        printf("Cannot edit %s (missing, not a text file, or larger than %d bytes)\n", path, CONSOLE_FILE_MAX_LEN - 1);

        return;
    }

    char* lineStart = fileBuf;

    for (int current = 1; current < target; current++) {
        char* lineEnd = strchr(lineStart, '\n');

        if (lineEnd == NULL) {
            printf("The file has only %d lines\n", current);

            return;
        }

        lineStart = lineEnd + 1;
    }

    if (!textReplaceRange(fileBuf, sizeof(fileBuf), lineStart - fileBuf, strcspn(lineStart, "\r\n"), args)) {
        printf("The file would be too large\n");

        return;
    }

    writeFile(path, fileBuf);
}

static void printNetworksResult(WifiNetworksResult result) {
    switch (result) {
        case WIFI_NETWORKS_OK:
            printf("OK\n");
            uiRequestRedraw(false);
            break;

        case WIFI_NETWORKS_NOT_FOUND:
            printf("Network not saved\n");
            break;

        case WIFI_NETWORKS_FULL:
            printf("No space for other networks (max %d)\n", WIFI_NETWORKS_MAX);
            break;

        case WIFI_NETWORKS_INVALID:
            printf("The name must have 1-32 characters and the password 8-64 (or none)\n");
            break;

        case WIFI_NETWORKS_NOT_EDITABLE:
            printf("%s has entries that would be lost: fix it by hand\n", WIFI_NETWORKS_JSON_PATH);
            break;

        case WIFI_NETWORKS_FILE_ERROR:
            printf("Cannot write %s\n", WIFI_NETWORKS_JSON_PATH);
            break;
    }
}

static void wifiPrintStatus() {
    char ip[16];

    if (!wifiIsEnabled()) {
        printf("WiFi off\n");
    }
    else if (wifiGetIpAddress(ip, sizeof(ip))) {
        printf("WiFi connected to ");
        printName(wifiGetSsid());
        printf(", IP %s\n", ip);
    }
    else if (wifiGetState() == WIFI_STATE_CONNECTING) {
        printf("WiFi connecting to ");
        printName(wifiGetSsid());
        printf("\n");
    }
    else {
        printf("WiFi on, not connected\n");
    }
}

static void wifiPrintSaved() {
    static SavedNetworksList saved;
    wifiNetworksLoad(&saved);

    for (int i = 0; i < saved.count; i++) {
        printName(saved.networks[i].ssid);
        printf("%s%s\n", saved.networks[i].password[0] == '\0' ? " (open)" : "", saved.networks[i].autoConnect ? " (auto)" : "");
    }

    if (saved.count == 0) {
        printf("No saved networks\n");
    }
}

static void wifiPrintScan() {
    static WifiScanResult results[WIFI_SCAN_MAX_RESULTS];

    printf("Scanning...\n");

    int count = wifiScanNetworks(results, WIFI_SCAN_MAX_RESULTS);

    for (int i = 0; i < count; i++) {
        printName(results[i].ssid);
        printf("%s\n", results[i].isOpen ? " (open)" : "");
    }

    printf("%d networks found\n", count);
}

static void wifiConnectSaved(const char* ssid) {
    static SavedNetworksList saved;
    char password[WIFI_NETWORKS_PASSWORD_MAX_LEN];

    wifiNetworksLoad(&saved);

    if (!wifiNetworksFind(&saved, ssid, password)) {
        printf("Network not saved: use wifi add first\n");

        return;
    }

    printf("Connecting (up to %d s)...\n", WIFI_CONNECT_TIMEOUT_MS / 1000);

    if (!wifiConnect(ssid, password)) {
        printf("Connection failed\n");
    }
    else {
        wifiPrintStatus();
    }

    uiRequestRedraw(false);
}

// Returns false if the argument is neither on nor off.
static bool readOnOff(const char* text, bool* out) {
    if (text == NULL || (strcasecmp(text, "on") != 0 && strcasecmp(text, "off") != 0)) {
        return false;
    }

    *out = strcasecmp(text, "on") == 0;

    return true;
}

static void printAutoResult(bool isSaved) {
    if (isSaved) {
        printf("OK: used from the next start\n");
    }
    else {
        printf("Cannot write %s\n", SD_PATH_SETTINGS_JSON);
    }
}

static void wifiSetAuto(char* args) {
    bool enable;

    if (!readOnOff(nextArgument(&args), &enable)) {
        printUsage("wifi auto on|off [name]   (without a name: the WiFi itself when the badge starts)");

        return;
    }

    char* ssid = lastArgument(&args);

    if (ssid != NULL) {
        printNetworksResult(wifiNetworksSetAutoConnect(ssid, enable));
    }
    else {
        printAutoResult(settingsSetWifiAuto(enable));
    }
}

static void runWifi(char* args) {
    char* action = nextArgument(&args);

    if (action == NULL) {
        action = "";
    }

    if (strcasecmp(action, "on") == 0 || strcasecmp(action, "off") == 0) {
        bool enable = strcasecmp(action, "on") == 0;

        bool isDone = settingsSetWifi(enable);
        uiRequestRedraw(false);

        printf("%s\n", isDone ? "OK" : "The radio module does not answer");
    }
    else if (strcasecmp(action, "status") == 0) {
        wifiPrintStatus();
        printf("When the badge starts: %s\n", settingsGetWifiStart());
    }
    else if (strcasecmp(action, "auto") == 0) {
        wifiSetAuto(args);
    }
    else if (strcasecmp(action, "list") == 0) {
        wifiPrintSaved();
    }
    else if (strcasecmp(action, "add") == 0) {
        char* ssid = nextArgument(&args);
        char* password = lastArgument(&args);

        if (ssid == NULL) {
            printUsage("wifi add <name> [password]   (quotes if the name has spaces)");

            return;
        }

        printNetworksResult(wifiNetworksAdd(ssid, password != NULL ? password : ""));
    }
    else if (strcasecmp(action, "remove") == 0) {
        char* ssid = lastArgument(&args);

        if (ssid == NULL) {
            printUsage("wifi remove <name>");

            return;
        }

        printNetworksResult(wifiNetworksRemove(ssid));
    }
    else if (strcasecmp(action, "scan") == 0 || strcasecmp(action, "connect") == 0 || strcasecmp(action, "disconnect") == 0) {
        if (!wifiIsEnabled()) {
            printf("WiFi is off: use wifi on first\n");
        }
        else if (strcasecmp(action, "scan") == 0) {
            wifiPrintScan();
        }
        else if (strcasecmp(action, "disconnect") == 0) {
            wifiDisconnect();
            wifiAutoConnectPause();
            uiRequestRedraw(false);
            printf("OK\n");
        }
        else {
            char* ssid = lastArgument(&args);

            if (ssid == NULL) {
                printUsage("wifi connect <name>");

                return;
            }

            wifiConnectSaved(ssid);
        }
    }
    else {
        printUsage("wifi on|off|auto|status|scan|list|add|remove|connect|disconnect");
    }
}

static void btPrintScan() {
    static BleDevice devices[BLE_MAX_DEVICES];

    printf("Scanning for %d s...\n", CONSOLE_BT_SCAN_MS / 1000);

    int count = bleScanDevices(devices, BLE_MAX_DEVICES, CONSOLE_BT_SCAN_MS);

    for (int i = 0; i < count; i++) {
        const uint8_t* address = devices[i].address;

        printf("%02X:%02X:%02X:%02X:%02X:%02X %4d dBm  ", address[0], address[1], address[2], address[3], address[4], address[5], devices[i].rssi);
        printName(devices[i].name[0] != '\0' ? devices[i].name : "(no name)");

        if (devices[i].isBadge) {
            char badgeId[BLE_BADGE_ID_LEN];

            bleGetBadgeId(address, badgeId);
            printf(" [UHBadge %s]", badgeId);
        }

        printf("\n");
    }

    printf("%d devices found\n", count);
}

static void runBt(char* args) {
    char* action = nextArgument(&args);

    if (action == NULL) {
        action = "";
    }

    if (strcasecmp(action, "on") == 0 || strcasecmp(action, "off") == 0) {
        bool enable = strcasecmp(action, "on") == 0;

        bool isDone = settingsSetBluetooth(enable);
        uiRequestRedraw(false);

        printf("%s\n", isDone ? "OK" : "The radio module does not answer");
    }
    else if (strcasecmp(action, "status") == 0) {
        printf("Bluetooth %s\n", bleIsEnabled() ? "on" : "off");
        printf("When the badge starts: %s\n", settingsGetBluetoothStart());
    }
    else if (strcasecmp(action, "auto") == 0) {
        bool enable;

        if (!readOnOff(nextArgument(&args), &enable)) {
            printUsage("bt auto on|off");

            return;
        }

        printAutoResult(settingsSetBluetoothAuto(enable));
    }
    else if (strcasecmp(action, "scan") == 0) {
        if (!bleIsEnabled()) {
            printf("Bluetooth is off: use bt on first\n");

            return;
        }

        btPrintScan();
    }
    else {
        printUsage("bt on|off|auto|status|scan");
    }
}

static void printContactFields(const char* path) {
    static char value[CONSOLE_VALUE_MAX_LEN];
    char key[CONSOLE_KEY_MAX_LEN];

    if (!storageReadEntireTextFile(path, fileBuf, sizeof(fileBuf))) {
        printf("Cannot read ");
        printName(path);
        printf("\n");

        return;
    }

    const char* p = fileBuf;
    const char* end = fileBuf + strlen(fileBuf);

    while (jsonNextStringMember(&p, end, key, sizeof(key), value, sizeof(value))) {
        printName(key);
        printf(": ");
        printName(value[0] != '\0' ? value : "(empty)");
        printf("\n");
    }
}

// Removes the extension from the name. Returns false if it is not the file of a contact.
static bool readContactName(StorageEntry* entry) {
    size_t length = strlen(entry->name);
    size_t extensionLength = strlen(CONTACT_FILE_EXTENSION);

    if (entry->isDirectory || length <= extensionLength || strcasecmp(&entry->name[length - extensionLength], CONTACT_FILE_EXTENSION) != 0) {
        return false;
    }

    entry->name[length - extensionLength] = '\0';

    return true;
}

// The files are called "<name>-<badge>": the name or the badge alone are enough, if there is only one.
static bool isContactMatch(const char* contact, const char* wanted) {
    const char* separator = strrchr(contact, '-');

    if (wanted == NULL || strcasecmp(contact, wanted) == 0) {
        return true;
    }

    if (separator == NULL) {
        return false;
    }

    size_t nameLength = separator - contact;

    return strcasecmp(separator + 1, wanted) == 0 || (strlen(wanted) == nameLength && strncasecmp(contact, wanted, nameLength) == 0);
}

// Counts the received contacts that match, or all of them if wanted is NULL, and prints them if requested.
// The last one is copied in found; a contact with exactly the wanted name counts as the only one.
static int findContacts(const char* wanted, bool print, char* found) {
    static StorageEntry entries[STORAGE_MAX_ENTRIES];
    int first = 0;
    int matches = 0;
    int count;

    do {
        watchdog_update();
        count = storageListDirFrom(SD_DIR_CONTACTS, first, entries);
        first += count;

        for (int i = 0; i < count; i++) {
            if (!readContactName(&entries[i]) || !isContactMatch(entries[i].name, wanted)) {
                continue;
            }

            matches++;

            if (print) {
                printName(entries[i].name);
                printf("\n");
            }

            if (found != NULL) {
                strcpy(found, entries[i].name);

                if (strcasecmp(found, wanted) == 0) {
                    return 1;
                }
            }
        }
    } while (count == STORAGE_MAX_ENTRIES);

    return matches;
}

static bool findContactPath(const char* wanted, char* path, size_t pathSize) {
    char name[STORAGE_MAX_NAME_LEN];
    int matches = findContacts(wanted, false, name);

    if (matches == 0) {
        printf("Contact not found: use contacts list\n");

        return false;
    }

    if (matches > 1) {
        printf("More than one contact, use the whole name:\n");
        findContacts(wanted, true, NULL);

        return false;
    }

    snprintf(path, pathSize, "%s/%s%s", SD_DIR_CONTACTS, name, CONTACT_FILE_EXTENSION);

    return true;
}

static void runContacts(char* args) {
    char* action = nextArgument(&args);
    char* name = lastArgument(&args);
    char path[CONSOLE_PATH_MAX_LEN];

    if (!sdStructureIsReady()) {
        printf("SD card not ready\n");
    }
    else if (action != NULL && strcasecmp(action, "list") == 0) {
        printf("%d contacts received\n", findContacts(NULL, true, NULL));
    }
    else if (action != NULL && name != NULL && strcasecmp(action, "show") == 0) {
        if (findContactPath(name, path, sizeof(path))) {
            printContactFields(path);
        }
    }
    else if (action != NULL && name != NULL && strcasecmp(action, "remove") == 0) {
        if (findContactPath(name, path, sizeof(path))) {
            printf("%s\n", storageDeleteFile(path) ? "OK" : "Cannot delete the contact");
        }
    }
    else {
        printUsage("contacts list, contacts show|remove <name>");
    }
}

static void exchangeSetField(const char* field, const char* value) {
    switch (contactExchangeSetField(field, value)) {
        case EXCHANGE_FIELD_OK:
            printf("OK\n");
            break;

        case EXCHANGE_FIELD_INVALID:
            printf("Name or value of the field too long\n");
            break;

        case EXCHANGE_FIELD_TOO_LARGE:
            printf("The contact would be too long to be sent\n");
            break;

        case EXCHANGE_FIELD_FILE_ERROR:
            printf("Cannot update %s\n", SD_PATH_CONTACTS_EXCHANGE_JSON);
            break;
    }
}

static void runExchange(char* args) {
    char* action = nextArgument(&args);

    if (action != NULL && strcasecmp(action, "show") == 0) {
        printContactFields(SD_PATH_CONTACTS_EXCHANGE_JSON);

        return;
    }

    char* field = nextArgument(&args);
    char* value = lastArgument(&args);

    if (action == NULL || strcasecmp(action, "set") != 0 || field == NULL || field[0] == '\0' || value == NULL) {
        printUsage("exchange show, exchange set <field> <value>   (\"\" to not send it)");

        return;
    }

    exchangeSetField(field, value);
}

static void runNfc(char* args) {
    char* type = nextArgument(&args);
    char* value = lastArgument(&args);

    if (type != NULL && strcasecmp(type, "clear") == 0) {
        printf("%s\n", nfcClear() ? "OK" : "NFC write failed");

        return;
    }

    NfcKind kind = nfcKindFromString(type);

    if (value == NULL || (kind == NFC_KIND_AUTO && strcasecmp(type, "auto") != 0)) {
        printUsage("nfc url|email|phone|text|auto <value>, nfc clear");

        return;
    }

    if (nfcSend(kind, value)) {
        printf("OK: bring a phone close to the badge, it is deleted after %d minutes\n", NFC_CLEAR_AFTER_MS / 60000);
    }
    else {
        printf("NFC write failed (chip not answering, or value too long)\n");
    }
}

static void drawChecker() {
    for (int y = 0; y < EINK_HEIGHT; y += CONSOLE_EINK_CHECKER_SIZE) {
        for (int x = 0; x < EINK_WIDTH; x += CONSOLE_EINK_CHECKER_SIZE) {
            if ((x + y) / CONSOLE_EINK_CHECKER_SIZE % 2 == 0) {
                fbDrawRect(x, y, CONSOLE_EINK_CHECKER_SIZE, CONSOLE_EINK_CHECKER_SIZE, true, FB_BLACK);
            }
        }
    }
}

static void showTestPattern(const char* name) {
    printf("%s: ", name);

    einkWriteFramebuffer(fbGetBuffer());

    uint32_t start = to_ms_since_boot(get_absolute_time());
    bool finished = einkUpdate(false);
    uint32_t elapsed = to_ms_since_boot(get_absolute_time()) - start;

    if (!finished) {
        printf("TIMEOUT, the display stays busy\n");
    }
    else if (elapsed < CONSOLE_EINK_MIN_REFRESH_MS) {
        printf("NO ANSWER, check the connector (%lu ms)\n", (unsigned long)elapsed);
    }
    else {
        printf("OK (%lu ms)\n", (unsigned long)elapsed);
    }
}

static void runEink(char* args) {
    char* action = nextArgument(&args);

    if (action == NULL || strcasecmp(action, "test") != 0) {
        printUsage("eink test");

        return;
    }

    if (crashGuardIsBlocked(CRASH_GUARD_DISPLAY)) {
        crashGuardAllow(CRASH_GUARD_DISPLAY);
        einkInit();
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_DISPLAY);

    fbClear();
    fbDrawRect(0, 0, EINK_WIDTH, EINK_HEIGHT, true, FB_BLACK);
    showTestPattern("Black");

    fbClear();
    showTestPattern("White");

    drawChecker();
    showTestPattern("Checkerboard");

    fbClear();
    fbDrawRect(0, 0, EINK_WIDTH, EINK_HEIGHT, false, FB_BLACK);
    fbDrawText(8, 8, "UHBADGE DISPLAY TEST 0123456789 ÀÈÉÌÒÙ ÇÑÖ €", FB_BLACK, EINK_WIDTH - 16);
    showTestPattern("Border and text");

    crashGuardLeave(previousParts);

    uiRequestRedraw(true);
}

static void printBlockedParts() {
    bool isFirst = true;

    for (int i = 0; i < CRASH_GUARD_PART_COUNT; i++) {
        if (crashGuardIsBlocked(1 << i)) {
            printf("%s%s", isFirst ? "Not started, the badge kept crashing: " : ", ", crashGuardGetName(1 << i));
            isFirst = false;
        }
    }

    if (!isFirst) {
        printf("\n  To try again: wifi on, bt on, eink test, or the RUN button for everything\n");
    }
}

static void runStatus(char* args) {
    char badgeId[BLE_BADGE_ID_LEN];

    printf("Badge: %s\n", bleGetOwnBadgeId(badgeId) ? badgeId : "unknown (the radio module does not answer)");
    printf("Uptime: %lu s\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) / 1000));
    printf("Last restart: %s\n", lastRestartByWatchdog ? "watchdog (the firmware was blocked)" : "normal");
    printf("SD: %s\n", sdStructureIsReady() ? "ready" : "not ready");
    wifiPrintStatus();
    printf("Bluetooth %s\n", bleIsEnabled() ? "on" : "off");
    printBlockedParts();
}

static void runHelp(char* args);

static const Command commands[] = {
    { "help",           "help", runHelp },
    { "status",         "status                             state of the badge", runStatus },
    { "badge",          "badge                              show the badge fields", runBadge },
    { "setUsername",    "setUsername <name>                 change firstName", runSetUsername },
    { "set",            "set <field> <value>                change a badge field", runSet },
    { "ls",             "ls [folder]                        list the files of the SD", runLs },
    { "cat",            "cat <file>                         show a file", runCat },
    { "write",          "write <file> <text>                replace a file", runWrite },
    { "setLine",        "setLine <file> <number> <text>     replace a line of a file", runSetLine },
    { "wifi",           "wifi on|off|status|scan|disconnect\n  wifi list                          saved networks\n  wifi add <name> [password]\n  wifi remove|connect <name>\n  wifi auto on|off                   turn it on when the badge starts\n  wifi auto on|off <name>            connect to a saved network by itself", runWifi },
    { "bt",             "bt on|off|status|scan\n  bt auto on|off                     turn it on when the badge starts", runBt },
    { "contacts",       "contacts list                      contacts received from the other badges\n  contacts show|remove <name>", runContacts },
    { "exchange",       "exchange show                      contact given to the other badges\n  exchange set <field> <value>", runExchange },
    { "nfc",            "nfc url|email|phone|text|auto <value>\n  nfc clear", runNfc },
    { "eink",           "eink test                          test the display (~15 s)", runEink }
};

static void runHelp(char* args) {
    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        printf("  %s\n", commands[i].usage);
    }

    printf("Use quotes for names with spaces: wifi add \"My Network\" password\n");
}

static void runLine() {
    char* args = line;
    char* name = nextArgument(&args);

    if (name == NULL) {
        return;
    }

    for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
        if (strcasecmp(commands[i].name, name) == 0) {
            commands[i].run(args);

            return;
        }
    }

    printf("Unknown command: type help\n");
}

static void printPrompt() {
    printf("> ");
}

static void eraseLastCharacter() {
    if (lineLen == 0) {
        return;
    }

    // A UTF-8 character can take more than one byte
    while (lineLen > 1 && ((unsigned char)line[lineLen - 1] & 0xC0) == 0x80) {
        lineLen--;
    }

    lineLen--;
    printf("\b \b");
}

// Arrows and other special keys arrive as "ESC [ ... letter": they are ignored.
static bool consumeEscape(char c) {
    if (c == 0x1B) {
        escapeState = ESCAPE_STARTED;

        return true;
    }

    if (escapeState == ESCAPE_STARTED) {
        escapeState = (c == '[' || c == 'O') ? ESCAPE_SEQUENCE : ESCAPE_NONE;

        return true;
    }

    if (escapeState == ESCAPE_SEQUENCE) {
        if (c >= 0x40 && c <= 0x7E) {
            escapeState = ESCAPE_NONE;
        }

        return true;
    }

    return false;
}

static void endLine() {
    printf("\n");

    line[lineLen] = '\0';

    if (lineTooLong) {
        printf("Line too long (max %d characters)\n", CONSOLE_LINE_MAX_LEN - 1);
    }
    else {
        runLine();
    }

    memset(line, 0, sizeof(line));
    lineLen = 0;
    lineTooLong = false;

    printPrompt();
}

// Returns true if the character completed a line.
static bool handleCharacter(char c) {
    bool afterCarriageReturn = lastWasCarriageReturn;
    lastWasCarriageReturn = (c == '\r');

    if (consumeEscape(c)) {
        return false;
    }

    if (c == '\n' && afterCarriageReturn) {
        return false;
    }

    if (c == '\r' || c == '\n') {
        endLine();

        return true;
    }

    if (c == '\b' || c == 0x7F) {
        eraseLastCharacter();

        return false;
    }

    if ((unsigned char)c < 0x20) {
        return false;
    }

    if (lineLen >= CONSOLE_LINE_MAX_LEN - 1) {
        lineTooLong = true;

        return false;
    }

    line[lineLen++] = c;
    putchar(c);

    return false;
}

void consoleInit(bool restartedByWatchdog) {
    lastRestartByWatchdog = restartedByWatchdog;

    printf("\nUHBadge console: type help for the commands\n");

    if (!sdStructureIsReady()) {
        printf("SD card not ready: the commands that use files will fail\n");
    }

    printPrompt();
}

void consolePoll(uint32_t durationMs) {
    // The UART keeps only 32 characters (~2.8 ms at 115200 baud): a single long sleep would lose pasted text
    for (uint32_t i = 0; i < durationMs; i++) {
        int c;

        while ((c = getchar_timeout_us(0)) >= 0) {
            if (handleCharacter((char)c)) {
                return;
            }
        }

        sleep_ms(1);
    }
}
