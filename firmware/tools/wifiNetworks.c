#include "wifiNetworks.h"
#include "storage.h"

#include <string.h>
#include <stdio.h>

#define WIFI_NETWORKS_JSON_MAX_LEN 4096
#define WIFI_NETWORKS_PASSWORD_MIN_LEN 8

static SavedNetworksList editList;
static char editBuf[WIFI_NETWORKS_JSON_MAX_LEN];

static bool findJsonStringFieldBounded(const char* searchFrom, const char* searchEnd, const char* key, char* out, size_t outSize) {
    char needle[32];
    snprintf(needle, sizeof(needle), "\"%s\"", key);

    const char* keyPos = strstr(searchFrom, needle);

    if (keyPos == NULL || keyPos >= searchEnd) {
        return false;
    }

    const char* colon = strchr(keyPos, ':');

    if (colon == NULL || colon >= searchEnd) {
        return false;
    }

    const char* valueStart = strchr(colon, '"');

    if (valueStart == NULL || valueStart >= searchEnd) {
        return false;
    }

    valueStart++;

    const char* valueEnd = strchr(valueStart, '"');

    if (valueEnd == NULL || valueEnd > searchEnd) {
        return false;
    }

    size_t len = valueEnd - valueStart;

    if (len >= outSize) {
        len = outSize - 1;
    }

    memcpy(out, valueStart, len);
    out[len] = '\0';

    return true;
}

void wifiNetworksLoad(SavedNetworksList* out) {
    memset(out, 0, sizeof(SavedNetworksList));

    static char jsonBuf[WIFI_NETWORKS_JSON_MAX_LEN];

    if (!storageReadTextFile(WIFI_NETWORKS_JSON_PATH, jsonBuf, sizeof(jsonBuf))) {
        return;
    }

    const char* arrayStart = strchr(jsonBuf, '[');
    const char* arrayEnd = arrayStart != NULL ? strrchr(jsonBuf, ']') : NULL;

    if (arrayStart == NULL || arrayEnd == NULL) {
        return;
    }

    const char* p = arrayStart;

    while (out->count < WIFI_NETWORKS_MAX) {
        const char* objStart = strchr(p, '{');

        if (objStart == NULL || objStart >= arrayEnd) {
            break;
        }

        const char* objEnd = strchr(objStart, '}');

        if (objEnd == NULL || objEnd > arrayEnd) {
            break;
        }

        SavedNetwork* net = &out->networks[out->count];
        bool hasSsid = findJsonStringFieldBounded(objStart, objEnd, "ssid", net->ssid, sizeof(net->ssid));
        bool hasPassword = findJsonStringFieldBounded(objStart, objEnd, "password", net->password, sizeof(net->password));

        if (hasSsid && hasPassword) {
            out->count++;
        }

        p = objEnd + 1;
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

    if (!storageReadEntireTextFile(WIFI_NETWORKS_JSON_PATH, editBuf, sizeof(editBuf)) || strchr(editBuf, '\\') != NULL) {
        return WIFI_NETWORKS_NOT_EDITABLE;
    }

    int entries = 0;

    for (const char* p = strchr(editBuf, '{'); p != NULL; p = strchr(p + 1, '{')) {
        entries++;
    }

    wifiNetworksLoad(&editList);

    // The first '{' is the one of the whole document
    return entries == editList.count + 1 ? WIFI_NETWORKS_OK : WIFI_NETWORKS_NOT_EDITABLE;
}

static WifiNetworksResult saveEdited() {
    size_t len = snprintf(editBuf, sizeof(editBuf), "{\n    \"networks\": [");

    for (int i = 0; i < editList.count; i++) {
        const SavedNetwork* net = &editList.networks[i];

        len += snprintf(&editBuf[len], sizeof(editBuf) - len, "%s\n        { \"ssid\": \"%s\", \"password\": \"%s\" }", i > 0 ? "," : "", net->ssid, net->password);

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
    const char* unsupported = "\"\\{}";
    size_t ssidLen = strlen(ssid);
    size_t passwordLen = strlen(password);

    if (ssidLen == 0 || ssidLen >= WIFI_NETWORKS_SSID_MAX_LEN || strpbrk(ssid, unsupported) != NULL) {
        return WIFI_NETWORKS_INVALID;
    }

    if (passwordLen >= WIFI_NETWORKS_PASSWORD_MAX_LEN || (passwordLen > 0 && passwordLen < WIFI_NETWORKS_PASSWORD_MIN_LEN) || strpbrk(password, unsupported) != NULL) {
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
