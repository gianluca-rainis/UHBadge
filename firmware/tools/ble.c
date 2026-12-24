#include "ble.h"
#include "radio.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <btstack.h>
#include <string.h>

#define UHBADGE_BLE_COMPANY_ID 0xFFFF
#define BLE_STOP_TIMEOUT_MS 2000
#define UHBADGE_BLE_MAGIC "UHBG" // recognize other UHBadges

static btstack_packet_callback_registration_t hciEventCallbackRegistration;
static NearbyBadge nearbyBadges[BLE_MAX_NEARBY_BADGES];
static int nearbyBadgeCount = 0;
static bool bleEnabledFlag = false;
static bool stackConfigured = false;
static char lastAdvertisedName[BLE_MAX_NAME_LEN] = "UHBadge";

static uint8_t advData[31];
static uint8_t advDataLen = 0;

static BleDevice* scannedDevices = NULL; // NULL when bleScanDevices() is not running
static int scannedDevicesMax = 0;
static int scannedDevicesCount = 0;

static void buildAdvertisingData(const char* badgeName) {
    size_t nameLen = strlen(badgeName);

    if (nameLen > BLE_MAX_NAME_LEN - 1) {
        nameLen = BLE_MAX_NAME_LEN - 1;
    }

    uint8_t idx = 0;

    advData[idx++] = 0x02;
    advData[idx++] = 0x01;
    advData[idx++] = 0x06;

    uint8_t payloadLen = 2 + 4 + nameLen; // Company ID + magic + badge name

    advData[idx++] = payloadLen + 1;
    advData[idx++] = 0xFF;
    advData[idx++] = UHBADGE_BLE_COMPANY_ID & 0xFF;
    advData[idx++] = (UHBADGE_BLE_COMPANY_ID >> 8) & 0xFF;

    memcpy(&advData[idx], UHBADGE_BLE_MAGIC, 4);
    idx += 4;
    memcpy(&advData[idx], badgeName, nameLen);
    idx += nameLen;

    advDataLen = idx;
}

static bool parseUhbadgeAdvertising(const uint8_t* data, uint8_t len, char* nameOut) {
    uint8_t i = 0;

    while (i + 1 < len) {
        uint8_t structLen = data[i];

        // The data comes from any nearby device
        if (structLen == 0 || i + 1 + structLen > len) {
            break;
        }

        uint8_t adType = data[i + 1];
        const uint8_t* adData = &data[i + 2];
        uint8_t adDataLen = structLen - 1;

        if (adType == 0xFF && adDataLen >= 6 && memcmp(&adData[2], UHBADGE_BLE_MAGIC, 4) == 0) {
            uint8_t nameLen = adDataLen - 6;

            if (nameLen > BLE_MAX_NAME_LEN - 1) {
                nameLen = BLE_MAX_NAME_LEN - 1;
            }

            memcpy(nameOut, &adData[6], nameLen);
            nameOut[nameLen] = '\0';

            return true;
        }

        i += structLen + 1;
    }

    return false;
}

static void upsertNearbyBadge(const char* name, int8_t rssi) {
    uint32_t now = to_ms_since_boot(get_absolute_time());

    for (int i = 0; i < nearbyBadgeCount; i++) {
        if (strncmp(nearbyBadges[i].name, name, BLE_MAX_NAME_LEN) == 0) {
            nearbyBadges[i].rssi = rssi;
            nearbyBadges[i].lastSeenMs = now;

            return;
        }
    }

    if (nearbyBadgeCount < BLE_MAX_NEARBY_BADGES) {
        strncpy(nearbyBadges[nearbyBadgeCount].name, name, BLE_MAX_NAME_LEN - 1);
        nearbyBadges[nearbyBadgeCount].rssi = rssi;
        nearbyBadges[nearbyBadgeCount].lastSeenMs = now;
        nearbyBadgeCount++;
    }
}

static void removeStaleBadges() {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    int writeIdx = 0;

    for (int readIdx = 0; readIdx < nearbyBadgeCount; readIdx++) {
        if (now - nearbyBadges[readIdx].lastSeenMs < BLE_NEARBY_TIMEOUT_MS) {
            if (writeIdx != readIdx) {
                nearbyBadges[writeIdx] = nearbyBadges[readIdx];
            }

            writeIdx++;
        }
    }

    nearbyBadgeCount = writeIdx;
}

static void readDeviceName(const uint8_t* data, uint8_t len, char* nameOut) {
    ad_context_t context;

    for (ad_iterator_init(&context, len, data); ad_iterator_has_more(&context); ad_iterator_next(&context)) {
        uint8_t type = ad_iterator_get_data_type(&context);

        if (type != BLUETOOTH_DATA_TYPE_COMPLETE_LOCAL_NAME && type != BLUETOOTH_DATA_TYPE_SHORTENED_LOCAL_NAME) {
            continue;
        }

        size_t nameLen = ad_iterator_get_data_len(&context);

        if (nameLen > BLE_DEVICE_NAME_MAX_LEN - 1) {
            nameLen = BLE_DEVICE_NAME_MAX_LEN - 1;
        }

        memcpy(nameOut, ad_iterator_get_data(&context), nameLen);
        nameOut[nameLen] = '\0';

        return;
    }
}

static void recordScannedDevice(const bd_addr_t address, int8_t rssi, const uint8_t* data, uint8_t len) {
    BleDevice* device = NULL;

    for (int i = 0; i < scannedDevicesCount; i++) {
        if (memcmp(scannedDevices[i].address, address, BLE_ADDRESS_LEN) == 0) {
            device = &scannedDevices[i];
        }
    }

    if (device == NULL) {
        if (scannedDevicesCount >= scannedDevicesMax) {
            return;
        }

        device = &scannedDevices[scannedDevicesCount++];

        memset(device, 0, sizeof(BleDevice));
        memcpy(device->address, address, BLE_ADDRESS_LEN);
    }

    device->rssi = rssi;

    char badgeName[BLE_MAX_NAME_LEN];

    if (parseUhbadgeAdvertising(data, len, badgeName)) {
        device->isBadge = true;
        strcpy(device->name, badgeName);
    }
    else {
        readDeviceName(data, len, device->name);
    }
}

static void packetHandler(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    if (packetType != HCI_EVENT_PACKET) {
        return;
    }

    uint8_t eventType = hci_event_packet_get_type(packet);

    if (eventType == BTSTACK_EVENT_STATE) {
        return;
    }

    if (eventType == GAP_EVENT_ADVERTISING_REPORT) {
        int8_t rssi = gap_event_advertising_report_get_rssi(packet);
        uint8_t dataLen = gap_event_advertising_report_get_data_length(packet);
        const uint8_t* data = gap_event_advertising_report_get_data(packet);

        char name[BLE_MAX_NAME_LEN];

        if (parseUhbadgeAdvertising(data, dataLen, name)) {
            upsertNearbyBadge(name, rssi);
        }

        if (scannedDevices != NULL) {
            bd_addr_t address;

            gap_event_advertising_report_get_address(packet, address);
            recordScannedDevice(address, rssi, data, dataLen);
        }
    }
}

// Turns off the controller and prepares the stack to be started again from the beginning.
static void bleStop() {
    hci_power_control(HCI_POWER_OFF);

    absolute_time_t deadline = make_timeout_time_ms(BLE_STOP_TIMEOUT_MS);

    while (hci_get_state() != HCI_STATE_OFF) {
        if (time_reached(deadline)) {
            return; // the radio stays on: removing the driver under a running stack would block the firmware
        }

        watchdog_update();
        radioPoll();
        sleep_ms(5);
    }

    // Without this, after a restart of the driver the stack would not be registered to receive its events
    hci_remove_event_handler(&hciEventCallbackRegistration);
    sm_deinit();
    btstack_crypto_deinit();
    l2cap_deinit();

    stackConfigured = false;

    radioRelease(RADIO_USER_BLE);
}

bool bleInit() {
    if (!radioInit(RADIO_USER_BLE)) {
        return false;
    }

    if (!stackConfigured) {
        l2cap_init();
        sm_init();

        hciEventCallbackRegistration.callback = &packetHandler;
        hci_add_event_handler(&hciEventCallbackRegistration);

        stackConfigured = true;
    }

    if (hci_power_control(HCI_POWER_ON) != 0) {
        bleStop();

        return false;
    }

    return true;
}

bool bleStartAdvertising(const char* badgeName) {
    strncpy(lastAdvertisedName, badgeName, BLE_MAX_NAME_LEN - 1);
    lastAdvertisedName[BLE_MAX_NAME_LEN - 1] = '\0';

    buildAdvertisingData(badgeName);

    uint16_t advIntervalMin = 0x0800;
    uint16_t advIntervalMax = 0x0800;
    bd_addr_t nullAddr;

    memset(nullAddr, 0, sizeof(nullAddr));

    gap_advertisements_set_params(advIntervalMin, advIntervalMax, 0x03, 0, nullAddr, 0x07, 0x00);
    gap_advertisements_set_data(advDataLen, advData);
    gap_advertisements_enable(1);

    return true;
}

bool bleStartScanning() {
    // 30 ms every 300 ms: receiving is what consumes the most, and it also takes radio time from the WiFi.
    // The other badges are found more slowly, so BLE_NEARBY_TIMEOUT_MS has to be long.
    gap_set_scan_parameters(0, 0x01E0, 0x0030);
    gap_start_scan();

    return true;
}

int bleScanDevices(BleDevice* out, int maxCount, uint32_t durationMs) {
    if (!bleEnabledFlag) {
        return 0;
    }

    scannedDevicesMax = maxCount;
    scannedDevicesCount = 0;
    scannedDevices = out;

    // Active scan: many devices send their name only when asked for it. It is short, so it can use the radio more
    gap_set_scan_parameters(1, 0x0060, 0x0030);
    gap_start_scan();

    absolute_time_t deadline = make_timeout_time_ms(durationMs);

    while (!time_reached(deadline)) {
        watchdog_update();
        radioPoll();
        sleep_ms(5);
    }

    scannedDevices = NULL;

    bleStartScanning();

    return scannedDevicesCount;
}

void blePoll() {
    removeStaleBadges();
}

int bleGetNearbyBadges(NearbyBadge* out) {
    memcpy(out, nearbyBadges, sizeof(NearbyBadge) * nearbyBadgeCount);

    return nearbyBadgeCount;
}

bool bleIsEnabled() {
    return bleEnabledFlag;
}

void bleSetEnabled(bool enabled) {
    if (enabled == bleEnabledFlag) {
        return;
    }

    if (enabled) {
        if (!bleInit()) {
            return;
        }

        // BTstack applies these requests as soon as the controller has finished starting up
        bleStartAdvertising(lastAdvertisedName);
        bleStartScanning();
    }
    else {
        gap_advertisements_enable(0);
        gap_stop_scan();
        bleStop();

        nearbyBadgeCount = 0;
    }

    bleEnabledFlag = enabled;
}
