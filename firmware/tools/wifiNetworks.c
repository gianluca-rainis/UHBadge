#include "wifiNetworks.h"
#include "json.h"
#include "storage.h"

#include <string.h>
#include <stdio.h>

#define WIFI_NETWORKS_JSON_MAX_LEN 10240
#define WIFI_NETWORKS_PASSWORD_MIN_LEN 8

static SavedNetworksList editList;
static char editBuf[WIFI_NETWORKS_JSON_MAX_LEN];

// Fills the list and returns how many entries were left out: incomplete, too long or beyond the maximum.
static int parseNetworks(const char* json, SavedNetworksList* out) {
    const char* jsonEnd = json + strlen(json);
    const char* arrayStart = jsonFindValue(json, jsonEnd, "networks");

    if (arrayStart == NULL || *arrayStart != '[') {
        arrayStart = strchr(json, '[');
    }

    const char* arrayEnd = arrayStart != NULL ? jsonFindClosing(arrayStart, jsonEnd) : NULL;

    if (arrayEnd == NULL) {
        return 1;
    }

    int skipped = 0;
    const char* p = arrayStart;

    while ((p = memchr(p, '{', arrayEnd - p)) != NULL) {
        const char* objEnd = jsonFindClosing(p, arrayEnd);

        if (objEnd == NULL) {
            return skipped + 1;
        }

        // Larger than the fields of SavedNetwork, to notice the values that do not fit
        char ssid[WIFI_NETWORKS_SSID_MAX_LEN + 8];
        char password[WIFI_NETWORKS_PASSWORD_MAX_LEN + 8];

        bool isValid = jsonReadString(p, objEnd, "ssid", ssid, sizeof(ssid)) && jsonReadString(p, objEnd, "password", password, sizeof(password));

        if (isValid && strlen(ssid) < WIFI_NETWORKS_SSID_MAX_LEN && strlen(password) < WIFI_NETWORKS_PASSWORD_MAX_LEN && out->count < WIFI_NETWORKS_MAX) {
            strcpy(out->networks[out->count].ssid, ssid);
            strcpy(out->networks[out->count].password, password);
            jsonReadBool(p, objEnd, "autoConnect", &out->networks[out->count].autoConnect);
            out->count++;
        }
        else {
            skipped++;
        }

        p = objEnd + 1;
    }

    return skipped;
}

void wifiNetworksLoad(SavedNetworksList* out) {
    memset(out, 0, sizeof(SavedNetworksList));

    static char jsonBuf[WIFI_NETWORKS_JSON_MAX_LEN];

    if (storageReadTextFile(WIFI_NETWORKS_JSON_PATH, jsonBuf, sizeof(jsonBuf))) {
        parseNetworks(jsonBuf, out);
    }
}

bool wifiNetworksFind(const SavedNetworksList* list, const char* ssid, char* passwordOut) {
    for (int i = 0; i < list->count; i++) {
        if (strcmp(list->networks[i].ssid, ssid) == 0) {
            strncpy(passwordOut, list->networks[i].password, WIFI_NETWORKS_PASSWORD_MAX_LEN - 1);
            passwordOut[WIFI_NETWORKS_PASSWORD_MAX_LEN - 1] = '\0';
            
            return true;
        }
    }

    return false;
}

bool wifiNetworksHasAutoConnect(const SavedNetworksList* list) {
    for (int i = 0; i < list->count; i++) {
        if (list->networks[i].autoConnect) {
            return true;
        }
    }

    return false;
}

static int findIndex(const SavedNetworksList* list, const char* ssid) {
    for (int i = 0; i < list->count; i++) {
        if (strcmp(list->networks[i].ssid, ssid) == 0) {
            return i;
        }
    }

    return -1;
}

// The file is rewritten from the loaded list, so everything in it must have been understood.
static WifiNetworksResult loadForEdit() {
    memset(&editList, 0, sizeof(editList));

    if (!storageExists(WIFI_NETWORKS_JSON_PATH)) {
        return WIFI_NETWORKS_OK;
    }

    if (!storageReadEntireTextFile(WIFI_NETWORKS_JSON_PATH, editBuf, sizeof(editBuf))) {
        return WIFI_NETWORKS_NOT_EDITABLE;
    }

    return parseNetworks(editBuf, &editList) == 0 ? WIFI_NETWORKS_OK : WIFI_NETWORKS_NOT_EDITABLE;
}

static WifiNetworksResult saveEdited() {
    size_t len = snprintf(editBuf, sizeof(editBuf), "{\n    \"networks\": [");

    for (int i = 0; i < editList.count; i++) {
        char ssid[JSON_ESCAPED_LEN(WIFI_NETWORKS_SSID_MAX_LEN)];
        char password[JSON_ESCAPED_LEN(WIFI_NETWORKS_PASSWORD_MAX_LEN)];

        jsonEscape(editList.networks[i].ssid, ssid, sizeof(ssid));
        jsonEscape(editList.networks[i].password, password, sizeof(password));

        len += snprintf(&editBuf[len], sizeof(editBuf) - len, "%s\n        { \"ssid\": \"%s\", \"password\": \"%s\", \"autoConnect\": %s }", i > 0 ? "," : "", ssid, password, editList.networks[i].autoConnect ? "true" : "false");

        if (len >= sizeof(editBuf)) {
            return WIFI_NETWORKS_FULL;
        }
    }

    len += snprintf(&editBuf[len], sizeof(editBuf) - len, "%s]\n}\n", editList.count > 0 ? "\n    " : "");

    if (len >= sizeof(editBuf)) {
        return WIFI_NETWORKS_FULL;
    }

    return storageWriteTextFile(WIFI_NETWORKS_JSON_PATH, editBuf) ? WIFI_NETWORKS_OK : WIFI_NETWORKS_FILE_ERROR;
}

WifiNetworksResult wifiNetworksAdd(const char* ssid, const char* password) {
    size_t ssidLen = strlen(ssid);
    size_t passwordLen = strlen(password);

    if (ssidLen == 0 || ssidLen >= WIFI_NETWORKS_SSID_MAX_LEN) {
        return WIFI_NETWORKS_INVALID;
    }

    if (passwordLen >= WIFI_NETWORKS_PASSWORD_MAX_LEN || (passwordLen > 0 && passwordLen < WIFI_NETWORKS_PASSWORD_MIN_LEN)) {
        return WIFI_NETWORKS_INVALID;
    }

    WifiNetworksResult result = loadForEdit();

    if (result != WIFI_NETWORKS_OK) {
        return result;
    }

    int index = findIndex(&editList, ssid);

    if (index < 0) {
        if (editList.count >= WIFI_NETWORKS_MAX) {
            return WIFI_NETWORKS_FULL;
        }

        index = editList.count++;
        editList.networks[index].autoConnect = false;
    }

    strcpy(editList.networks[index].ssid, ssid);
    strcpy(editList.networks[index].password, password);

    return saveEdited();
}

WifiNetworksResult wifiNetworksRemove(const char* ssid) {
    WifiNetworksResult result = loadForEdit();

    if (result != WIFI_NETWORKS_OK) {
        return result;
    }

    int index = findIndex(&editList, ssid);

    if (index < 0) {
        return WIFI_NETWORKS_NOT_FOUND;
    }

    editList.count--;

    for (int i = index; i < editList.count; i++) {
        editList.networks[i] = editList.networks[i + 1];
    }

    return saveEdited();
}

WifiNetworksResult wifiNetworksSetAutoConnect(const char* ssid, bool autoConnect) {
    WifiNetworksResult result = loadForEdit();

    if (result != WIFI_NETWORKS_OK) {
        return result;
    }

    int index = findIndex(&editList, ssid);

    if (index < 0) {
        return WIFI_NETWORKS_NOT_FOUND;
    }

    editList.networks[index].autoConnect = autoConnect;

    return saveEdited();
}
