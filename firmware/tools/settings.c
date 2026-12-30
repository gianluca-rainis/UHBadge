#include "settings.h"
#include "ble.h"
#include "crashGuard.h"
#include "json.h"
#include "sdStructure.h"
#include "storage.h"
#include "wifi.h"
#include "wifiNetworks.h"
#include "hardware/watchdog.h"

#include <stdio.h>
#include <string.h>

#define SETTINGS_JSON_MAX_LEN 256

typedef enum {
    CHOICE_NONE, // the user has never changed it
    CHOICE_OFF,
    CHOICE_ON
} Choice;

typedef struct {
    Choice wifi;
    Choice bluetooth;
} Choices;

static Choice readChoice(const char* json, const char* key) {
    bool value;

    if (!jsonReadBool(json, json + strlen(json), key, &value)) {
        return CHOICE_NONE;
    }

    return value ? CHOICE_ON : CHOICE_OFF;
}

static Choices loadChoices() {
    char json[SETTINGS_JSON_MAX_LEN];
    Choices choices = { CHOICE_NONE, CHOICE_NONE };

    if (storageReadTextFile(SD_PATH_SETTINGS_JSON, json, sizeof(json))) {
        choices.wifi = readChoice(json, "wifi");
        choices.bluetooth = readChoice(json, "bluetooth");
    }

    return choices;
}

static void saveChoices(Choices choices) {
    char json[SETTINGS_JSON_MAX_LEN];
    size_t len = snprintf(json, sizeof(json), "{");

    if (choices.wifi != CHOICE_NONE) {
        len += snprintf(&json[len], sizeof(json) - len, "\n    \"wifi\": %s", choices.wifi == CHOICE_ON ? "true" : "false");
    }

    if (choices.bluetooth != CHOICE_NONE) {
        len += snprintf(&json[len], sizeof(json) - len, "%s\n    \"bluetooth\": %s", choices.wifi != CHOICE_NONE ? "," : "", choices.bluetooth == CHOICE_ON ? "true" : "false");
    }

    snprintf(&json[len], sizeof(json) - len, "\n}\n");
    storageWriteTextFile(SD_PATH_SETTINGS_JSON, json);
}

static void switchWifi(bool enabled) {
    int previousParts = crashGuardEnter(CRASH_GUARD_WIFI);

    wifiSetEnabled(enabled);

    if (wifiIsEnabled()) {
        crashGuardWatch(CRASH_GUARD_WIFI);
    }

    crashGuardLeave(previousParts);
}

static void switchBluetooth(bool enabled) {
    int previousParts = crashGuardEnter(CRASH_GUARD_BLUETOOTH);

    bleSetEnabled(enabled);

    if (bleIsEnabled()) {
        crashGuardWatch(CRASH_GUARD_BLUETOOTH);
    }

    crashGuardLeave(previousParts);
}

bool settingsSetWifi(bool enabled) {
    if (enabled) {
        crashGuardAllow(CRASH_GUARD_WIFI);
    }

    switchWifi(enabled);

    if (wifiIsEnabled() != enabled) {
        return false;
    }

    if (sdStructureIsReady()) {
        Choices choices = loadChoices();

        choices.wifi = enabled ? CHOICE_ON : CHOICE_OFF;
        saveChoices(choices);
    }

    return true;
}

bool settingsSetBluetooth(bool enabled) {
    if (enabled) {
        crashGuardAllow(CRASH_GUARD_BLUETOOTH);
    }

    switchBluetooth(enabled);

    if (bleIsEnabled() != enabled) {
        return false;
    }

    if (sdStructureIsReady()) {
        Choices choices = loadChoices();

        choices.bluetooth = enabled ? CHOICE_ON : CHOICE_OFF;
        saveChoices(choices);
    }

    return true;
}

static bool hasAutoConnectNetworks() {
    static SavedNetworksList saved;

    wifiNetworksLoad(&saved);

    return wifiNetworksHasAutoConnect(&saved);
}

void settingsRestore() {
    if (!sdStructureIsReady()) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_SD);

    storageRecoverFile(SD_PATH_SETTINGS_JSON);

    Choices choices = loadChoices();

    // Loading the firmware of the radio is slow: with a faulty chip the timeouts would add up
    bool isWifiWanted = choices.wifi == CHOICE_ON || (choices.wifi == CHOICE_NONE && hasAutoConnectNetworks());

    if (isWifiWanted && !crashGuardIsBlocked(CRASH_GUARD_WIFI)) {
        watchdog_update();
        switchWifi(true);
    }

    if (choices.bluetooth == CHOICE_ON && !crashGuardIsBlocked(CRASH_GUARD_BLUETOOTH)) {
        watchdog_update();
        switchBluetooth(true);
    }

    watchdog_update();

    crashGuardLeave(previousParts);
}
