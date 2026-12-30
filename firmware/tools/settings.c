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
    Choice wifiAuto; // CHOICE_NONE = at the start it goes back as it was left
    Choice bluetoothAuto;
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
    Choices choices = { CHOICE_NONE, CHOICE_NONE, CHOICE_NONE, CHOICE_NONE };

    if (storageReadTextFile(SD_PATH_SETTINGS_JSON, json, sizeof(json))) {
        choices.wifi = readChoice(json, "wifi");
        choices.bluetooth = readChoice(json, "bluetooth");
        choices.wifiAuto = readChoice(json, "wifiAuto");
        choices.bluetoothAuto = readChoice(json, "bluetoothAuto");
    }

    return choices;
}

static void appendChoice(char* json, size_t jsonSize, const char* key, Choice choice) {
    size_t len = strlen(json);

    if (choice != CHOICE_NONE) {
        snprintf(&json[len], jsonSize - len, "%s\n    \"%s\": %s", len > 1 ? "," : "", key, choice == CHOICE_ON ? "true" : "false");
    }
}

static bool saveChoices(Choices choices) {
    char json[SETTINGS_JSON_MAX_LEN] = "{";

    appendChoice(json, sizeof(json), "wifi", choices.wifi);
    appendChoice(json, sizeof(json), "bluetooth", choices.bluetooth);
    appendChoice(json, sizeof(json), "wifiAuto", choices.wifiAuto);
    appendChoice(json, sizeof(json), "bluetoothAuto", choices.bluetoothAuto);

    size_t len = strlen(json);
    snprintf(&json[len], sizeof(json) - len, "\n}\n");

    return storageWriteTextFile(SD_PATH_SETTINGS_JSON, json);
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

bool settingsSetWifiAuto(bool enabled) {
    Choices choices = loadChoices();

    choices.wifiAuto = enabled ? CHOICE_ON : CHOICE_OFF;

    return saveChoices(choices);
}

bool settingsSetBluetoothAuto(bool enabled) {
    Choices choices = loadChoices();

    choices.bluetoothAuto = enabled ? CHOICE_ON : CHOICE_OFF;

    return saveChoices(choices);
}

static const char* describeStart(Choice choice) {
    if (choice == CHOICE_NONE) {
        return "as it was left";
    }

    return choice == CHOICE_ON ? "always on" : "always off";
}

const char* settingsGetWifiStart() {
    return describeStart(loadChoices().wifiAuto);
}

const char* settingsGetBluetoothStart() {
    return describeStart(loadChoices().bluetoothAuto);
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
    Choice wifi = choices.wifiAuto != CHOICE_NONE ? choices.wifiAuto : choices.wifi;
    Choice bluetooth = choices.bluetoothAuto != CHOICE_NONE ? choices.bluetoothAuto : choices.bluetooth;
    bool isWifiWanted = wifi == CHOICE_ON || (wifi == CHOICE_NONE && hasAutoConnectNetworks());

    if (isWifiWanted && !crashGuardIsBlocked(CRASH_GUARD_WIFI)) {
        watchdog_update();
        switchWifi(true);
    }

    if (bluetooth == CHOICE_ON && !crashGuardIsBlocked(CRASH_GUARD_BLUETOOTH)) {
        watchdog_update();
        switchBluetooth(true);
    }

    watchdog_update();

    crashGuardLeave(previousParts);
}
