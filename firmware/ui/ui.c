#include "ui.h"
#include "eink.h"
#include "../tools/sdStructure.h"
#include "../tools/storage.h"
#include "../tools/badgeData.h"
#include "../tools/contactExchange.h"
#include "../tools/crashGuard.h"
#include "../tools/contactsData.h"
#include "../tools/qrRender.h"
#include "../tools/nfc.h"
#include "../tools/settings.h"
#include "../tools/wifi.h"
#include "../tools/wifiNetworks.h"
#include "../tools/ble.h"
#include "pico/stdlib.h"

static ScreenId currentScreen = SCREEN_BADGE;
static bool needsRedraw = true;
static uint32_t lastRefreshMs = 0;
static int partialRefreshCount = UI_MAX_PARTIAL_REFRESHES; // the first refresh must be full

int selected = 0;
int scroll = 0;
int menuTotalElements = 0;

static int contactSelectedLink = 0;
static int contactScroll = 0;
static ContactsData contacts;

typedef enum {
    CONTACT_NFC_IDLE,    // nothing is being sent
    CONTACT_NFC_SENDING, // the selected link is written on the tag and was read back correctly
    CONTACT_NFC_ERROR    // the write failed (chip missing, busy or data not verified)
} ContactNfcState;

static ContactNfcState contactNfcState = CONTACT_NFC_IDLE;

static int settingsFocus = 0; // 0 = WiFi, 1 = Bluetooth
static int settingsMode = 0; // 0 = toggle, 1 = Wifi network list
static WifiScanResult scannedNetworks[WIFI_SCAN_MAX_RESULTS];
static int scannedCount = 0;
static bool isWaitingScan = false;
static WifiState drawnWifiState = WIFI_STATE_DISCONNECTED;
static int wifiListSelected = 0;
static int wifiListScroll = 0;
static SavedNetworksList savedNetworks;
static bool showUnsavedNetworkMessage = false;

static ScreenId screenBeforeExchange = SCREEN_BADGE;
static ExchangeState drawnExchangeState = EXCHANGE_IDLE;

static void openWifi();
static void openBluetooth();
static void openNfc();
static void openSettings();

static App apps[] = {
    { "WiFi", NULL, openWifi },
    { "Bluetooth", NULL, openBluetooth },
    { "NFC", NULL, openNfc },
    { "Settings", NULL, openSettings },
};

static void openWifi() {
    uiGoToScreen(SCREEN_SETTINGS);
}

static void openBluetooth() {
    uiGoToScreen(SCREEN_SETTINGS);
}

static void openNfc() {
    uiGoToScreen(SCREEN_SETTINGS);
}

static void openSettings() {
    uiGoToScreen(SCREEN_SETTINGS);
}

void uiGoToScreen(ScreenId screen) {
    currentScreen = screen;
    needsRedraw = true;
}

void uiRequestRedraw(bool fullRefresh) {
    needsRedraw = true;

    if (fullRefresh) {
        partialRefreshCount = UI_MAX_PARTIAL_REFRESHES;
    }
}

static void truncateForLine(const char* text, char* out, size_t outSize, int maxChars) {
    if (fbTextLength(text) <= maxChars) {
        snprintf(out, outSize, "%s", text);

        return;
    }

    int length = fbTextAdvance(text, maxChars - 3) - text;

    snprintf(out, outSize, "%.*s...", length, text);
}

// Writes the text of a row and returns the marker shown at its end, or NULL.
typedef const char* (*ListRowReader)(int index, char* out, size_t outSize);

static void drawListRow(int y, int lines, const char* text, const char* marker, bool isSelected, int width) {
    int color = isSelected ? FB_WHITE : FB_BLACK;
    int maxChars = LIST_MAX_LINE_CHARS - (marker != NULL ? (int)strlen(marker) + 1 : 0);

    if (isSelected) {
        // It starts 3 rows above the text to contain the accents
        fbDrawRect(0, y - 3, width, lines * LIST_LINE_HEIGHT, true, FB_BLACK);
    }

    for (int i = 0; i < lines; i++) {
        char line[LIST_TEXT_MAX_LEN];

        if (i == lines - 1) {
            truncateForLine(text, line, sizeof(line), maxChars);
        }
        else {
            const char* next = fbTextAdvance(text, maxChars);

            snprintf(line, sizeof(line), "%.*s", (int)(next - text), text);
            text = next;
        }

        fbDrawText(4, y + i * LIST_LINE_HEIGHT, line, color, 0);
    }

    if (marker != NULL) {
        fbDrawText(EINK_WIDTH - 4 - (int)strlen(marker) * (FB_FONT_WIDTH + 1), y, marker, color, 0);
    }
}

static void drawScrollbar(int topY, int height, int scroll, int visibleCount, int count) {
    int thumbHeight = height * visibleCount / count;

    if (thumbHeight < 8) {
        thumbHeight = 8;
    }

    int thumbY = topY + (height - thumbHeight) * scroll / (count - visibleCount);

    fbDrawVline(EINK_WIDTH - 1, topY, height, FB_BLACK);
    fbDrawRect(EINK_WIDTH - 2, thumbY, 2, thumbHeight, true, FB_BLACK);
}

// Draws the part of the list around the selected row. The rows are cut at the end of the line,
// except the selected one, which takes as many lines as it needs to be read entirely.
static void drawList(int topY, int bottomY, int count, int selectedRow, int* scroll, ListRowReader readRow) {
    int totalLines = (bottomY - topY) / LIST_LINE_HEIGHT;
    char text[LIST_TEXT_MAX_LEN];

    const char* marker = readRow(selectedRow, text, sizeof(text));
    int maxChars = LIST_MAX_LINE_CHARS - (marker != NULL ? (int)strlen(marker) + 1 : 0);
    int selectedLines = (fbTextLength(text) + maxChars - 1) / maxChars;

    if (selectedLines < 1) {
        selectedLines = 1;
    }

    if (selectedLines > totalLines) {
        selectedLines = totalLines;
    }

    int visibleCount = totalLines - selectedLines + 1;

    if (visibleCount > count) {
        visibleCount = count;
    }

    if (*scroll > count - visibleCount) {
        *scroll = count - visibleCount;
    }

    if (selectedRow < *scroll) {
        *scroll = selectedRow;
    }

    if (selectedRow >= *scroll + visibleCount) {
        *scroll = selectedRow - visibleCount + 1;
    }

    bool hasScrollbar = count > visibleCount;
    int y = topY;

    for (int i = *scroll; i < *scroll + visibleCount; i++) {
        bool isSelected = (i == selectedRow);
        int lines = isSelected ? selectedLines : 1;

        marker = readRow(i, text, sizeof(text));
        drawListRow(y, lines, text, marker, isSelected, hasScrollbar ? EINK_WIDTH - 4 : EINK_WIDTH);

        y += lines * LIST_LINE_HEIGHT;
    }

    if (hasScrollbar) {
        drawScrollbar(topY - 3, totalLines * LIST_LINE_HEIGHT, *scroll, visibleCount, count);
    }
}

static void readButtonEdges(bool* upEdge, bool* downEdge, bool* leftEdge, bool* rightEdge, bool* confirmEdge) {
    *upEdge = buttonUpPressed();
    *downEdge = buttonDownPressed();
    *leftEdge = buttonLeftPressed();
    *rightEdge = buttonRightPressed();
    *confirmEdge = buttonConfirmPressed();
}

static void handleCrossNavigation(bool upEdge, bool downEdge, bool leftEdge, bool rightEdge) {
    switch (currentScreen) {
        case SCREEN_BADGE:
            if (upEdge) {
                settingsFocus = 0;
                settingsMode = 0;
                showUnsavedNetworkMessage = false;

                uiGoToScreen(SCREEN_SETTINGS);
            }

            if (downEdge) {
                contactSelectedLink = 0;
                contactNfcState = CONTACT_NFC_IDLE;
                
                uiGoToScreen(SCREEN_CONTACT);
            }

            if (leftEdge) {
                uiGoToScreen(SCREEN_APPS_MENU);
            }

            if (rightEdge) {
                uiGoToScreen(SCREEN_GITHUB);
            }
            break;

        case SCREEN_GITHUB:
            if (leftEdge) {
                uiGoToScreen(SCREEN_BADGE);
            }

            if (upEdge) {
                uiGoToScreen(SCREEN_GITHUB_TROPHIES);
            }
            
            if (downEdge) {
                uiGoToScreen(SCREEN_GITHUB_STATS);
            }
            break;

        case SCREEN_GITHUB_STATS:
            if (upEdge) {
                uiGoToScreen(SCREEN_GITHUB);
            }
            break;

        case SCREEN_GITHUB_TROPHIES:
            if (downEdge) {
                uiGoToScreen(SCREEN_GITHUB);
            }
            break;

        default:
            break;
    }
}

static void handleAppsMenuNavigation(bool upEdge, bool downEdge, bool leftEdge, bool rightEdge, bool confirmEdge) {
    int selectedRow = selected / MENU_COLS;
    int selectedCol = selected % MENU_COLS;
    int totalRows = (menuTotalElements + MENU_COLS - 1) / MENU_COLS;

    if (confirmEdge) {
        if (selected < menuTotalElements && apps[selected].open != NULL) {
            apps[selected].open();

            return;
        }
    }

    if (upEdge) {
        if (selectedRow > 0) {
            selected -= MENU_COLS;
            selectedRow--;
            
            if (selectedRow < scroll) {
                scroll--;
            }
        }

        needsRedraw = true;
    }

    if (downEdge) {
        if (selectedRow < totalRows - 1) {
            selected += MENU_COLS;
            selectedRow++;

            if (selectedRow >= scroll + MENU_ROWS) {
                scroll++;
            }
        }

        needsRedraw = true;
    }

    if (leftEdge) {
        if (selectedCol > 0) {
            selected--;
            selectedCol--;
        }

        needsRedraw = true;
    }

    if (rightEdge) {
        if (selectedCol < MENU_COLS - 1 && selected < menuTotalElements - 1) {
            selected++;
            selectedCol++;
        }
        else {
            uiGoToScreen(SCREEN_BADGE);
            return;
        }

        needsRedraw = true;
    }
}

static void handleContactsNavigation(bool upEdge, bool downEdge, bool leftEdge, bool rightEdge, bool confirmEdge) {
    if (upEdge) {
        if (contactSelectedLink == 0) {
            nfcClear();
            contactNfcState = CONTACT_NFC_IDLE;

            uiGoToScreen(SCREEN_BADGE);
            
            return;
        }

        contactSelectedLink--;
        contactNfcState = CONTACT_NFC_IDLE;
        needsRedraw = true;
    }

    if (downEdge) {
        if (contactSelectedLink < contacts.linkCount - 1) {
            contactSelectedLink++;
            contactNfcState = CONTACT_NFC_IDLE;
            needsRedraw = true;
        }
    }

    if (rightEdge || confirmEdge) {
        contactsDataLoad(&contacts);

        if (contactSelectedLink < contacts.linkCount) {
            ContactLink* link = &contacts.links[contactSelectedLink];

            contactNfcState = nfcSend(nfcKindFromString(link->type), link->value) ? CONTACT_NFC_SENDING : CONTACT_NFC_ERROR;

            needsRedraw = true;
        }
    }

    if (leftEdge) {
        nfcClear();
        contactNfcState = CONTACT_NFC_IDLE;

        needsRedraw = true;
    }
}

static void openNetworkList() {
    isWaitingScan = wifiScanStart();
    scannedCount = 0;
    wifiListSelected = 0;
    showUnsavedNetworkMessage = false;
    settingsMode = 1;
}

static void connectToSelectedNetwork() {
    const WifiScanResult* network = &scannedNetworks[wifiListSelected];
    char password[WIFI_NETWORKS_PASSWORD_MAX_LEN] = "";

    wifiNetworksLoad(&savedNetworks);

    if (!wifiNetworksFind(&savedNetworks, network->ssid, password) && !network->isOpen) {
        showUnsavedNetworkMessage = true;

        return;
    }

    wifiStartConnect(network->ssid, password);
    settingsMode = 0;
    showUnsavedNetworkMessage = false;
}

static void handleSettingsNavigation(bool upEdge, bool downEdge, bool leftEdge, bool rightEdge, bool confirmEdge) {
    if (settingsMode == 0) {
        if (upEdge) {
            if (settingsFocus == 1) {
                settingsFocus = 0;
            }
            else {
                uiGoToScreen(SCREEN_BADGE);

                return;
            }

            needsRedraw = true;
        }

        if (downEdge) {
            if (settingsFocus == 0) {
                settingsFocus = 1;
            }
            else {
                uiGoToScreen(SCREEN_BADGE);

                return;
            }

            needsRedraw = true;
        }

        if (leftEdge || rightEdge || confirmEdge) {
            if (settingsFocus == 0) {
                if (wifiIsEnabled() && leftEdge) {
                    settingsSetWifi(false);
                }
                else if (wifiIsEnabled() || settingsSetWifi(true)) {
                    openNetworkList();
                }
            }
            else {
                settingsSetBluetooth(!bleIsEnabled());
            }

            needsRedraw = true;
        }

        return;
    }

    // settingsMode == 1: found WiFi networks list
    if (upEdge) {
        if (wifiListSelected > 0) {
            wifiListSelected--;
        }
        else {
            settingsMode = 0;
        }

        needsRedraw = true;
    }

    if (downEdge) {
        if (wifiListSelected < scannedCount - 1) {
            wifiListSelected++;
            needsRedraw = true;
        }
    }

    if (leftEdge) {
        settingsMode = 0;
        needsRedraw = true;
    }

    if ((rightEdge || confirmEdge) && scannedCount > 0) {
        connectToSelectedNetwork();

        needsRedraw = true;
    }
}

static void handleExchangeNavigation(bool leftEdge, bool confirmEdge) {
    // The state may have changed after it was drawn: the user would accept something not shown
    if (contactExchangeGetState() != drawnExchangeState) {
        return;
    }

    switch (drawnExchangeState) {
        case EXCHANGE_PROMPT:
        case EXCHANGE_NO_ANSWER:
        case EXCHANGE_REFUSED:
        case EXCHANGE_LINK_LOST:
        case EXCHANGE_FILE_ERROR:
            if (confirmEdge) {
                contactExchangeAccept();
            }
            else if (leftEdge) {
                contactExchangeClose();
            }
            break;

        case EXCHANGE_WAITING:
            if (leftEdge) {
                contactExchangeClose();
            }
            break;

        case EXCHANGE_DONE:
            if (leftEdge || confirmEdge) {
                contactExchangeClose();
            }
            break;

        default:
            break;
    }
}

static void drawSdProblem() {
    const char* message = NULL;

    switch (sdStructureGetStatus()) {
        case SD_STRUCTURE_NO_CARD:
            message = "INSERT THE SD CARD";
            break;

        case SD_STRUCTURE_NO_FILESYSTEM:
            message = "FORMAT SD AS FAT32";
            break;

        case SD_STRUCTURE_ERROR:
            message = "SD CARD ERROR";
            break;

        default:
            return;
    }

    fbDrawRect(0, 196, EINK_WIDTH, 16, true, FB_BLACK);
    fbDrawText((EINK_WIDTH - (int)strlen(message) * (FB_FONT_WIDTH + 1)) / 2, 201, message, FB_WHITE, 0);
}

static void drawBadgeScreen() {
    BadgeData badge;
    badgeDataLoad(&badge);

    int centerX = EINK_WIDTH / 2;

    if (!badge.found) {
        fbDrawText(4, 8, "TOP LEFT", FB_BLACK, 0);
        fbDrawText(EINK_WIDTH - 4 - 8 * (FB_FONT_WIDTH + 1), 8, "TOP RIGHT", FB_BLACK, 0);
        fbDrawRect(centerX - BADGE_IMAGE_DIAMETER / 2, 24, BADGE_IMAGE_DIAMETER, BADGE_IMAGE_DIAMETER, false, FB_BLACK);
        fbDrawText(4, 90, "FIRST NAME", FB_BLACK, 0);
        fbDrawText(4, 102, "LAST NAME", FB_BLACK, 0);
        fbDrawText(4, 130, "MIDDLE TOP", FB_BLACK, 0);
        fbDrawText(4, 142, "MIDDLE BOTTOM", FB_BLACK, 0);
        fbDrawText(4, EINK_HEIGHT - 16, "BOTTOM", FB_BLACK, 0);

        drawSdProblem();

        return;
    }

    if (badge.topLeft[0] != '\0') {
        fbDrawText(4, 8, badge.topLeft, FB_BLACK, 0);
    }

    if (badge.topRight[0] != '\0') {
        int textWidth = fbTextLength(badge.topRight) * (FB_FONT_WIDTH + 1);

        fbDrawText(EINK_WIDTH - 4 - textWidth, 8, badge.topRight, FB_BLACK, 0);
    }

    if (badge.imagePath[0] != '\0') {
        uint8_t imageBuf[BADGE_IMAGE_BUF_SIZE];
        size_t bytesRead = 0;

        if (storageReadBinaryFile(badge.imagePath, imageBuf, sizeof(imageBuf), &bytesRead) && bytesRead > 2) {
            uint8_t imgWidth = imageBuf[0];
            uint8_t imgHeight = imageBuf[1];

            if (imgWidth == BADGE_IMAGE_DIAMETER && imgHeight == BADGE_IMAGE_DIAMETER) {
                fbDrawBitmapCircular(centerX, 24 + BADGE_IMAGE_DIAMETER / 2, BADGE_IMAGE_DIAMETER, &imageBuf[2], FB_BLACK);
            }
        }
    }

    int lastNameY = 24 + BADGE_IMAGE_DIAMETER + 20;

    if (badge.firstName[0] != '\0') {
        fbDrawText(4, 24 + BADGE_IMAGE_DIAMETER + 8, badge.firstName, FB_BLACK, EINK_WIDTH - 8);

        // A long first name continues on other lines and moves the last name down
        lastNameY += (fbTextLength(badge.firstName) - 1) / LIST_MAX_LINE_CHARS * FB_LINE_HEIGHT;
    }

    if (badge.lastName[0] != '\0') {
        fbDrawText(4, lastNameY, badge.lastName, FB_BLACK, EINK_WIDTH - 8);
    }

    if (badge.middleTop[0] != '\0') {
        fbDrawText(4, EINK_HEIGHT - 64, badge.middleTop, FB_BLACK, EINK_WIDTH - 8);
    }

    if (badge.middleBottom[0] != '\0') {
        fbDrawText(4, EINK_HEIGHT - 44, badge.middleBottom, FB_BLACK, EINK_WIDTH - 8);
    }

    if (badge.bottom[0] != '\0') {
        fbDrawText(4, EINK_HEIGHT - 16, badge.bottom, FB_BLACK, EINK_WIDTH - 8);
    }
}

static const char* readContactRow(int index, char* out, size_t outSize) {
    snprintf(out, outSize, "%s: %s", contacts.links[index].label, contacts.links[index].value);

    if (index != contactSelectedLink || contactNfcState == CONTACT_NFC_IDLE) {
        return NULL;
    }

    return contactNfcState == CONTACT_NFC_SENDING ? "TX" : "ERR";
}

static void drawContactScreen() {
    contactsDataLoad(&contacts);

    if (!contacts.found || contacts.linkCount == 0) {
        fbDrawText(8, 16, "CONTACT INFO", FB_BLACK, 0);
        fbDrawText(8, 32, "NO LINKS FOUND", FB_BLACK, EINK_WIDTH - 16);

        contactSelectedLink = 0;

        return;
    }

    int linksStartY = 8;

    if (contacts.hasQrcode) {
        int qrHeight = qrRenderDraw(contacts.qrcodeData, 4);

        if (qrHeight > 0) {
            linksStartY = 4 + qrHeight + 8;
        }
        else {
            fbDrawText(8, 4, "QR: LINK TOO LONG", FB_BLACK, EINK_WIDTH - 16);
            linksStartY = 20;
        }
    }

    if (contactSelectedLink >= contacts.linkCount) {
        contactSelectedLink = contacts.linkCount - 1;
    }

    drawList(linksStartY, EINK_HEIGHT - 4, contacts.linkCount, contactSelectedLink, &contactScroll, readContactRow);
}

static const char* readNetworkRow(int index, char* out, size_t outSize) {
    char password[WIFI_NETWORKS_PASSWORD_MAX_LEN];

    snprintf(out, outSize, "%s", scannedNetworks[index].ssid);

    if (wifiNetworksFind(&savedNetworks, scannedNetworks[index].ssid, password)) {
        return "*";
    }

    return scannedNetworks[index].isOpen ? "OPEN" : NULL;
}

static void drawWifiStatus(int y) {
    const char* message = NULL;

    drawnWifiState = wifiGetState();

    switch (drawnWifiState) {
        case WIFI_STATE_CONNECTING:
            message = "WIFI CONNECTING...";
            break;

        case WIFI_STATE_CONNECTED:
            message = "WIFI CONNECTED";
            break;

        case WIFI_STATE_FAILED:
            message = "WIFI FAILED";
            break;

        default:
            return;
    }

    char ssid[LIST_TEXT_MAX_LEN];
    truncateForLine(wifiGetSsid(), ssid, sizeof(ssid), LIST_MAX_LINE_CHARS);

    fbDrawText(4, y, message, FB_BLACK, 0);
    fbDrawText(4, y + LIST_LINE_HEIGHT, ssid, FB_BLACK, 0);
}

static void drawSettingsScreen() {
    int centerX = EINK_WIDTH / 2;

    if (settingsMode == 1) {
        fbDrawText(4, 8, "SELECT NETWORK", FB_BLACK, 0);

        if (isWaitingScan) {
            fbDrawText(4, 28, "SCANNING...", FB_BLACK, 0);

            return;
        }

        if (scannedCount == 0) {
            fbDrawText(4, 28, "NO NETWORKS FOUND", FB_BLACK, EINK_WIDTH - 8);

            return;
        }

        wifiNetworksLoad(&savedNetworks);

        drawList(28, EINK_HEIGHT - (showUnsavedNetworkMessage ? 32 : 4), scannedCount, wifiListSelected, &wifiListScroll, readNetworkRow);

        if (showUnsavedNetworkMessage) {
            fbDrawText(4, EINK_HEIGHT - 24, "NO SAVED PASSWORD", FB_BLACK, 0);
            fbDrawText(4, EINK_HEIGHT - 12, "ADD TO SD TO CONNECT", FB_BLACK, 0);
        }

        return;
    }

    // settingsMode == 0
    int titleWidth = strlen("SETTINGS") * (FB_FONT_WIDTH + 1);
    fbDrawText(centerX - titleWidth / 2, 8, "SETTINGS", FB_BLACK, 0);

    int barY = 32;
    int barHeight = 24;

    bool wifiFocused = (settingsFocus == 0);
    fbDrawRect(4, barY, EINK_WIDTH - 8, barHeight, wifiFocused, wifiFocused ? FB_BLACK : FB_WHITE);

    if (!wifiFocused) {
        fbDrawRect(4, barY, EINK_WIDTH - 8, barHeight, false, FB_BLACK);
    }

    fbDrawText(10, barY + 8, "WIFI", wifiFocused ? FB_WHITE : FB_BLACK, 0);
    fbDrawText(EINK_WIDTH - 10 - 3 * (FB_FONT_WIDTH + 1), barY + 8, wifiIsEnabled() ? "ON" : "OFF", wifiFocused ? FB_WHITE : FB_BLACK, 0);

    barY += barHeight + 8;
    bool btFocused = (settingsFocus == 1);
    fbDrawRect(4, barY, EINK_WIDTH - 8, barHeight, btFocused, btFocused ? FB_BLACK : FB_WHITE);

    if (!btFocused) {
        fbDrawRect(4, barY, EINK_WIDTH - 8, barHeight, false, FB_BLACK);
    }

    fbDrawText(10, barY + 8, "BLUETOOTH", btFocused ? FB_WHITE : FB_BLACK, 0);
    fbDrawText(EINK_WIDTH - 10 - 3 * (FB_FONT_WIDTH + 1), barY + 8, bleIsEnabled() ? "ON" : "OFF", btFocused ? FB_WHITE : FB_BLACK, 0);

    drawWifiStatus(barY + barHeight + 12);

    if (wifiFocused && wifiIsEnabled()) {
        fbDrawText(4, barY + barHeight + 48, "LEFT: TURN OFF", FB_BLACK, 0);
        fbDrawText(4, barY + barHeight + 60, "RIGHT: NETWORKS", FB_BLACK, 0);
    }

    char badgeId[BLE_BADGE_ID_LEN];

    if (bleGetOwnBadgeId(badgeId)) {
        int idWidth = strlen(badgeId) * (FB_FONT_WIDTH + 1);
        fbDrawText(centerX - idWidth / 2, EINK_HEIGHT - 36, badgeId, FB_BLACK, 0);
    }

    int logoWidth = strlen("UHBADGE") * (FB_FONT_WIDTH + 1);
    fbDrawText(centerX - logoWidth / 2, EINK_HEIGHT - 20, "UHBADGE", FB_BLACK, 0);
}

static void drawGithubScreen() {
    fbDrawText(8, 16, "GITHUB BADGE", FB_BLACK, 0);
}

static void drawGithubStatsScreen() {
    fbDrawText(8, 16, "CONTRIBUTION GRAPH", FB_BLACK, EINK_WIDTH - 16);
}

static void drawGithubTrophiesScreen() {
    fbDrawText(8, 16, "TROPHIES", FB_BLACK, 0);
}

static void drawExchangeScreen() {
    const char* message = "";
    const char* confirmHint = NULL;
    const char* leftHint = NULL;

    drawnExchangeState = contactExchangeGetState();

    switch (drawnExchangeState) {
        case EXCHANGE_PROMPT:
            message = "SHARE CONTACTS WITH:";
            confirmHint = "CONFIRM: YES";
            leftHint = "LEFT: NO";
            break;

        case EXCHANGE_WAITING:
            message = "WAITING FOR:";
            leftHint = "LEFT: CANCEL";
            break;

        case EXCHANGE_SENDING:
            message = "EXCHANGING WITH:";
            break;

        case EXCHANGE_DONE:
            message = "CONTACT SAVED:";
            leftHint = "LEFT: CLOSE";
            break;

        case EXCHANGE_NO_ANSWER:
            message = "NO ANSWER FROM:";
            break;

        case EXCHANGE_REFUSED:
            message = "REFUSED BY:";
            break;

        case EXCHANGE_LINK_LOST:
            message = "LINK LOST WITH:";
            break;

        case EXCHANGE_FILE_ERROR:
            message = "SD FILE ERROR WITH:";
            break;

        default:
            break;
    }

    if (drawnExchangeState >= EXCHANGE_NO_ANSWER) {
        confirmHint = "CONFIRM: RETRY";
        leftHint = "LEFT: CLOSE";
    }

    fbDrawText(4, 8, "CONTACT EXCHANGE", FB_BLACK, 0);
    fbDrawHline(4, 22, EINK_WIDTH - 8, FB_BLACK);
    fbDrawText(4, 40, message, FB_BLACK, EINK_WIDTH - 8);
    fbDrawText(4, 64, contactExchangeGetPeerBadgeId(), FB_BLACK, 0);
    fbDrawText(4, 90, contactExchangeGetPeerName(), FB_BLACK, EINK_WIDTH - 8);

    if (confirmHint != NULL) {
        fbDrawText(4, EINK_HEIGHT - 32, confirmHint, FB_BLACK, 0);
    }

    if (leftHint != NULL) {
        fbDrawText(4, EINK_HEIGHT - 16, leftHint, FB_BLACK, 0);
    }
}

static void drawAppsMenuScreen() {
    int cellW = EINK_WIDTH / MENU_COLS - 2;
    int cellH = 48;

    for (int i = 0; i < MENU_VISIBLE && (scroll * MENU_COLS + i) < menuTotalElements; i++) {
        int index = scroll * MENU_COLS + i;
        int row = i / MENU_COLS;
        int col = i % MENU_COLS;

        int x = col * cellW;
        int y = row * cellH;

        bool isSelected = (index == selected);

        fbDrawRect(x + 2, y + 2, cellW - 4, cellH - 4, isSelected, isSelected ? FB_BLACK : FB_WHITE);

        if (!isSelected) {
            fbDrawRect(x + 2, y + 2, cellW - 4, cellH - 4, false, FB_BLACK);
        }

        fbDrawText(x + 8, y + cellH / 2 - 4, apps[index].name, isSelected ? FB_WHITE : FB_BLACK, cellW - 16);
    }
}

static void renderCurrentScreen() {
    if (crashGuardIsBlocked(CRASH_GUARD_DISPLAY)) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_DISPLAY);

    fbClear();

    switch (currentScreen) {
        case SCREEN_BADGE:
            drawBadgeScreen();
            break;

        case SCREEN_CONTACT:
            drawContactScreen();
            break;

        case SCREEN_SETTINGS:
            drawSettingsScreen();
            break;

        case SCREEN_GITHUB:
            drawGithubScreen();
            break;

        case SCREEN_GITHUB_STATS:
            drawGithubStatsScreen();
            break;

        case SCREEN_GITHUB_TROPHIES:
            drawGithubTrophiesScreen();
            break;

        case SCREEN_APPS_MENU:
            drawAppsMenuScreen();
            break;

        case SCREEN_EXCHANGE:
            drawExchangeScreen();
            break;
    }

    einkWriteFramebuffer(fbGetBuffer());

    bool isPartial = partialRefreshCount < UI_MAX_PARTIAL_REFRESHES;

    einkUpdate(isPartial);

    partialRefreshCount = isPartial ? partialRefreshCount + 1 : 0;
    lastRefreshMs = to_ms_since_boot(get_absolute_time());

    crashGuardLeave(previousParts);
}

void uiInit() {
    menuTotalElements = sizeof(apps) / sizeof(App);
    currentScreen = SCREEN_BADGE;

    renderCurrentScreen();
    needsRedraw = false;
}

// The connection and the scan go on in the background: the screen must show when something changes
static void pollContactNfc() {
    if (contactNfcState != CONTACT_NFC_SENDING || nfcHasMessage()) {
        return;
    }

    contactNfcState = CONTACT_NFC_IDLE;

    if (currentScreen == SCREEN_CONTACT) {
        needsRedraw = true;
    }
}

static void pollSettingsChanges() {
    if (currentScreen != SCREEN_SETTINGS) {
        return;
    }

    if (settingsMode == 0) {
        if (wifiGetState() != drawnWifiState) {
            needsRedraw = true;
        }
    }
    else if (isWaitingScan && !wifiScanIsActive()) {
        isWaitingScan = false;
        scannedCount = wifiScanGetResults(scannedNetworks, WIFI_SCAN_MAX_RESULTS);
        needsRedraw = true;
    }
}

static void pollExchange() {
    ExchangeState exchangeState = contactExchangeGetState();

    if (currentScreen == SCREEN_EXCHANGE) {
        if (exchangeState == EXCHANGE_IDLE) {
            uiGoToScreen(screenBeforeExchange);
        }
        else if (exchangeState != drawnExchangeState) {
            needsRedraw = true;
        }
    }
    else if (exchangeState != EXCHANGE_IDLE) {
        screenBeforeExchange = currentScreen;
        uiGoToScreen(SCREEN_EXCHANGE);
    }
}

void uiUpdate() {
    bool upEdge, downEdge, leftEdge, rightEdge, confirmEdge;
    
    readButtonEdges(&upEdge, &downEdge, &leftEdge, &rightEdge, &confirmEdge);

    bool hasPress = upEdge || downEdge || leftEdge || rightEdge || confirmEdge;

    // A press refers to what is on the display now, so it comes before the changes
    if (!hasPress) {
        pollContactNfc();
        pollSettingsChanges();
        pollExchange();
    }

    if (!hasPress && !needsRedraw) {
        if (to_ms_since_boot(get_absolute_time()) - lastRefreshMs > UI_DISPLAY_SLEEP_MS) {
            einkSleep();
        }

        return;
    }

    if (currentScreen == SCREEN_APPS_MENU) {
        handleAppsMenuNavigation(upEdge, downEdge, leftEdge, rightEdge, confirmEdge);
    }
    else if (currentScreen == SCREEN_CONTACT) {
        handleContactsNavigation(upEdge, downEdge, leftEdge, rightEdge, confirmEdge);
    }
    else if (currentScreen == SCREEN_SETTINGS) {
        handleSettingsNavigation(upEdge, downEdge, leftEdge, rightEdge, confirmEdge);
    }
    else if (currentScreen == SCREEN_EXCHANGE) {
        handleExchangeNavigation(leftEdge, confirmEdge);
    }
    else {
        handleCrossNavigation(upEdge, downEdge, leftEdge, rightEdge);
    }

    if (needsRedraw) {
        bool isExchangeOpening = currentScreen == SCREEN_EXCHANGE && contactExchangeGetState() == EXCHANGE_PROMPT;

        renderCurrentScreen();
        needsRedraw = false;

        if (isExchangeOpening) {
            // What was pressed before the question was visible is not an answer
            readButtonEdges(&upEdge, &downEdge, &leftEdge, &rightEdge, &confirmEdge);
        }
    }
}
