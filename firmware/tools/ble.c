#include "ble.h"
#include "radio.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <btstack.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define UHBADGE_BLE_COMPANY_ID 0xFFFF
#define BLE_STOP_TIMEOUT_MS 2000
#define BLE_NAME_BUFFER_LEN 64 // longer than what is advertised, so that the name is cut in one place only
#define UHBADGE_BLE_MAGIC "UHBG" // recognize other UHBadges
#define UHBADGE_BLE_MAGIC_WANTED "UHBX" // the same, when the owner has accepted an exchange
#define BLE_LINK_PSM 0x0081 // first of the range free to use
#define BLE_LINK_OPEN_TIMEOUT_MS 15000
#define BLE_LINK_CLOSE_TIMEOUT_MS 2000

static btstack_packet_callback_registration_t hciEventCallbackRegistration;
static NearbyBadge nearbyBadges[BLE_MAX_NEARBY_BADGES];
static int nearbyBadgeCount = 0;
static bool bleEnabledFlag = false;
static bool stackConfigured = false;
static char lastAdvertisedName[BLE_NAME_BUFFER_LEN] = "UHBadge";

static bool exchangeWanted = false;

static btstack_packet_callback_registration_t smEventCallbackRegistration;
static BleLinkState linkState = BLE_LINK_IDLE;
static hci_con_handle_t linkHandle = HCI_CON_HANDLE_INVALID;
static uint16_t linkCid = 0;
static uint8_t linkPeerAddress[BLE_ADDRESS_LEN];
static absolute_time_t linkDeadline;

static uint8_t linkReceiveBuffer[BLE_LINK_MESSAGE_MAX_LEN];
static char linkSendBuffer[BLE_LINK_MESSAGE_MAX_LEN]; // BTstack reads it until the message is completely sent
static size_t linkSendLen = 0;
static bool linkIsSending = false;

static char linkQueue[BLE_LINK_QUEUE_LEN][BLE_LINK_MESSAGE_MAX_LEN];
static int linkQueueCount = 0;

static uint8_t advData[31];
static uint8_t advDataLen = 0;

static BleDevice* scannedDevices = NULL; // NULL when bleScanDevices() is not running
static int scannedDevicesMax = 0;
static int scannedDevicesCount = 0;

static void buildAdvertisingData(const char* badgeName) {
    size_t nameLen = strlen(badgeName);

    if (nameLen > BLE_MAX_NAME_LEN - 1) {
        nameLen = BLE_MAX_NAME_LEN - 1;

        // An accented letter takes more than one byte and must not be cut in half
        while (nameLen > 0 && ((unsigned char)badgeName[nameLen] & 0xC0) == 0x80) {
            nameLen--;
        }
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

    memcpy(&advData[idx], exchangeWanted ? UHBADGE_BLE_MAGIC_WANTED : UHBADGE_BLE_MAGIC, 4);
    idx += 4;
    memcpy(&advData[idx], badgeName, nameLen);
    idx += nameLen;

    advDataLen = idx;
}

static bool parseUhbadgeAdvertising(const uint8_t* data, uint8_t len, char* nameOut, bool* wantsExchange) {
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

        bool isBadge = adType == 0xFF && adDataLen >= 6 && memcmp(&adData[2], UHBADGE_BLE_MAGIC, 4) == 0;
        *wantsExchange = adType == 0xFF && adDataLen >= 6 && memcmp(&adData[2], UHBADGE_BLE_MAGIC_WANTED, 4) == 0;

        if (isBadge || *wantsExchange) {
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

static void upsertNearbyBadge(const NearbyBadge* badge) {

    for (int i = 0; i < nearbyBadgeCount; i++) {
        if (memcmp(nearbyBadges[i].address, badge->address, BLE_ADDRESS_LEN) == 0) {
            nearbyBadges[i] = *badge;

            return;
        }
    }

    if (nearbyBadgeCount < BLE_MAX_NEARBY_BADGES) {
        nearbyBadges[nearbyBadgeCount++] = *badge;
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
    bool wantsExchange;

    if (parseUhbadgeAdvertising(data, len, badgeName, &wantsExchange)) {
        device->isBadge = true;
        strcpy(device->name, badgeName);
    }
    else {
        readDeviceName(data, len, device->name);
    }
}

static void linkSetState(BleLinkState newState, uint32_t timeoutMs) {
    linkState = newState;
    linkDeadline = make_timeout_time_ms(timeoutMs);
}

static void linkBegin(const uint8_t* address) {
    memcpy(linkPeerAddress, address, BLE_ADDRESS_LEN);

    linkCid = 0;
    linkIsSending = false;
    linkQueueCount = 0;

    linkSetState(BLE_LINK_CONNECTING, BLE_LINK_OPEN_TIMEOUT_MS);

    // Otherwise the radio time would be divided, and others could connect in the meantime
    gap_stop_scan();
    gap_advertisements_enable(0);
}

static void linkEnd() {
    linkState = BLE_LINK_IDLE;
    linkHandle = HCI_CON_HANDLE_INVALID;
    linkCid = 0;
    linkIsSending = false;

    gap_advertisements_enable(1);
    bleStartScanning();
}

static void linkDisconnect() {
    linkSetState(BLE_LINK_CLOSING, BLE_LINK_CLOSE_TIMEOUT_MS);
    gap_disconnect(linkHandle);
}

static void linkQueueMessage(const uint8_t* data, uint16_t size) {
    if (linkQueueCount >= BLE_LINK_QUEUE_LEN || size >= BLE_LINK_MESSAGE_MAX_LEN) {
        linkDisconnect(); // the protocol never sends so much

        return;
    }

    memcpy(linkQueue[linkQueueCount], data, size);
    linkQueue[linkQueueCount][size] = '\0';
    linkQueueCount++;
}

static void linkPacketHandler(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    if (packetType == L2CAP_DATA_PACKET) {
        linkQueueMessage(packet, size);

        return;
    }

    if (packetType != HCI_EVENT_PACKET) {
        return;
    }

    switch (hci_event_packet_get_type(packet)) {
        case L2CAP_EVENT_CBM_INCOMING_CONNECTION: {
            uint16_t cid = l2cap_event_cbm_incoming_connection_get_local_cid(packet);
            bool isExpected = linkState == BLE_LINK_CONNECTING && linkCid == 0 && l2cap_event_cbm_incoming_connection_get_handle(packet) == linkHandle;

            if (isExpected) {
                linkCid = cid;
                l2cap_cbm_accept_connection(cid, linkReceiveBuffer, sizeof(linkReceiveBuffer), L2CAP_LE_AUTOMATIC_CREDITS);
            }
            else {
                l2cap_cbm_decline_connection(cid, L2CAP_CBM_CONNECTION_RESULT_NO_RESOURCES_AVAILABLE);
            }
            break;
        }

        case L2CAP_EVENT_CBM_CHANNEL_OPENED:
            if (l2cap_event_cbm_channel_opened_get_status(packet) != ERROR_CODE_SUCCESS) {
                linkCid = 0;
                linkDisconnect();
            }
            else if (linkState == BLE_LINK_CONNECTING) {
                linkCid = l2cap_event_cbm_channel_opened_get_local_cid(packet);
                linkState = BLE_LINK_OPEN;
            }
            break;

        case L2CAP_EVENT_CAN_SEND_NOW:
            l2cap_send(linkCid, (const uint8_t*)linkSendBuffer, linkSendLen);
            break;

        case L2CAP_EVENT_PACKET_SENT:
            linkIsSending = false;

            if (linkState == BLE_LINK_CLOSING) {
                l2cap_disconnect(linkCid);
            }
            break;

        case L2CAP_EVENT_CHANNEL_CLOSED:
            linkCid = 0;
            linkDisconnect();
            break;

        default:
            break;
    }
}

static void smPacketHandler(uint8_t packetType, uint16_t channel, uint8_t* packet, uint16_t size) {
    if (packetType != HCI_EVENT_PACKET) {
        return;
    }

    switch (hci_event_packet_get_type(packet)) {
        case SM_EVENT_JUST_WORKS_REQUEST:
            // It only encrypts the link: the consent of the users is asked by the exchange
            sm_just_works_confirm(sm_event_just_works_request_get_handle(packet));
            break;

        case SM_EVENT_PAIRING_COMPLETE: {
            hci_con_handle_t handle = sm_event_pairing_complete_get_handle(packet);

            if (handle != linkHandle || linkState != BLE_LINK_CONNECTING) {
                break;
            }

            if (sm_event_pairing_complete_get_status(packet) != ERROR_CODE_SUCCESS) {
                linkDisconnect();
            }
            else if (gap_get_role(handle) == HCI_ROLE_MASTER) {
                uint8_t status = l2cap_cbm_create_channel(&linkPacketHandler, handle, BLE_LINK_PSM, linkReceiveBuffer, sizeof(linkReceiveBuffer), L2CAP_LE_AUTOMATIC_CREDITS, LEVEL_2, &linkCid);

                if (status != ERROR_CODE_SUCCESS) {
                    linkDisconnect();
                }
            }
            break;
        }

        default:
            break;
    }
}

static void handleConnectionComplete(const uint8_t* packet) {
    uint8_t status = gap_subevent_le_connection_complete_get_status(packet);
    hci_con_handle_t handle = gap_subevent_le_connection_complete_get_connection_handle(packet);
    bool isOutgoing = gap_subevent_le_connection_complete_get_role(packet) == HCI_ROLE_MASTER;

    if (status != ERROR_CODE_SUCCESS) {
        if (isOutgoing && linkHandle == HCI_CON_HANDLE_INVALID && linkState != BLE_LINK_IDLE) {
            linkEnd();
        }

        return;
    }

    if (isOutgoing && linkHandle == HCI_CON_HANDLE_INVALID && linkState != BLE_LINK_IDLE) {
        linkHandle = handle;

        if (linkState == BLE_LINK_CONNECTING) {
            sm_request_pairing(handle);
        }
        else {
            linkDisconnect(); // closed just before the connection was ready
        }
    }
    else if (!isOutgoing && linkState == BLE_LINK_IDLE) {
        bd_addr_t address;

        gap_subevent_le_connection_complete_get_peer_address(packet, address);
        linkBegin(address);
        linkHandle = handle;
    }
    else {
        gap_disconnect(handle);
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

    if (eventType == HCI_EVENT_META_GAP && hci_event_gap_meta_get_subevent_code(packet) == GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
        handleConnectionComplete(packet);
    }

    if (eventType == HCI_EVENT_DISCONNECTION_COMPLETE && linkState != BLE_LINK_IDLE && hci_event_disconnection_complete_get_connection_handle(packet) == linkHandle) {
        linkEnd();
    }

    if (eventType == GAP_EVENT_ADVERTISING_REPORT) {
        int8_t rssi = gap_event_advertising_report_get_rssi(packet);
        uint8_t dataLen = gap_event_advertising_report_get_data_length(packet);
        const uint8_t* data = gap_event_advertising_report_get_data(packet);

        NearbyBadge badge;

        if (parseUhbadgeAdvertising(data, dataLen, badge.name, &badge.wantsExchange)) {
            gap_event_advertising_report_get_address(packet, badge.address);
            badge.addressType = gap_event_advertising_report_get_address_type(packet);
            badge.rssi = rssi;
            badge.lastSeenMs = to_ms_since_boot(get_absolute_time());

            upsertNearbyBadge(&badge);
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
    sm_remove_event_handler(&smEventCallbackRegistration);
    l2cap_cbm_unregister_service(BLE_LINK_PSM);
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

        smEventCallbackRegistration.callback = &smPacketHandler;
        sm_add_event_handler(&smEventCallbackRegistration);
        sm_set_io_capabilities(IO_CAPABILITY_NO_INPUT_NO_OUTPUT);
        sm_set_authentication_requirements(SM_AUTHREQ_SECURE_CONNECTION); // no bonding: nothing is written in the flash

        l2cap_cbm_register_service(&linkPacketHandler, BLE_LINK_PSM, LEVEL_2);

        stackConfigured = true;
    }

    if (hci_power_control(HCI_POWER_ON) != 0) {
        bleStop();

        return false;
    }

    return true;
}

bool bleStartAdvertising(const char* badgeName) {
    if (badgeName != lastAdvertisedName) {
        snprintf(lastAdvertisedName, sizeof(lastAdvertisedName), "%s", badgeName);
    }

    buildAdvertisingData(badgeName);

    // 320 ms: with the scan of bleStartScanning() two badges notice each other in a few seconds
    uint16_t advIntervalMin = 0x0200;
    uint16_t advIntervalMax = 0x0200;
    bd_addr_t nullAddr;

    memset(nullAddr, 0, sizeof(nullAddr));

    gap_advertisements_set_params(advIntervalMin, advIntervalMax, 0x00, 0, nullAddr, 0x07, 0x00);
    gap_advertisements_set_data(advDataLen, advData);
    gap_advertisements_enable(linkState == BLE_LINK_IDLE);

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

void bleGetAddress(uint8_t* out) {
    gap_local_bd_addr(out);
}

// Changing anything here would change the name of every badge
void bleGetBadgeId(const uint8_t* address, char* out) {
    static const char consonants[] = "bdfghjklmnprstvz";
    static const char vowels[] = "aiou";

    // The first half of the address is the manufacturer, the second one is different in every module
    uint32_t value = (uint32_t)address[3] << 16 | (uint32_t)address[4] << 8 | address[5];

    // Every step is reversible, so different addresses always give different names, but similar ones do not look alike
    for (int i = 0; i < 2; i++) {
        value ^= value >> 12;
        value = value * 0x9E3779B1 & 0xFFFFFF;
    }

    value ^= value >> 12;

    for (int i = 0; i < BLE_BADGE_ID_LEN - 1; i += 2) {
        out[i] = consonants[value >> 2 & 0x0F];
        out[i + 1] = vowels[value & 0x03];
        value >>= 6;
    }

    out[0] = toupper((unsigned char)out[0]);
    out[BLE_BADGE_ID_LEN - 1] = '\0';
}

bool bleGetOwnBadgeId(char* out) {
    uint8_t address[BLE_ADDRESS_LEN];

    if (!radioGetBluetoothAddress(address)) {
        return false;
    }

    bleGetBadgeId(address, out);

    return true;
}

void bleSetExchangeWanted(bool wanted) {
    if (wanted == exchangeWanted) {
        return;
    }

    exchangeWanted = wanted;

    if (bleEnabledFlag) {
        buildAdvertisingData(lastAdvertisedName);
        gap_advertisements_set_data(advDataLen, advData);
    }
}

bool bleLinkConnect(const uint8_t* address, uint8_t addressType) {
    if (!bleEnabledFlag || linkState != BLE_LINK_IDLE) {
        return false;
    }

    bd_addr_t peerAddress;
    memcpy(peerAddress, address, sizeof(peerAddress));

    linkBegin(address);

    if (gap_connect(peerAddress, (bd_addr_type_t)addressType) != ERROR_CODE_SUCCESS) {
        linkEnd();

        return false;
    }

    return true;
}

BleLinkState bleLinkGetState() {
    return linkState;
}

const uint8_t* bleLinkGetPeerAddress() {
    return linkPeerAddress;
}

bool bleLinkSend(const char* text) {
    size_t length = strlen(text);

    if (linkState != BLE_LINK_OPEN || linkIsSending || length == 0 || length >= BLE_LINK_MESSAGE_MAX_LEN) {
        return false;
    }

    memcpy(linkSendBuffer, text, length);
    linkSendLen = length;
    linkIsSending = true;

    l2cap_request_can_send_now_event(linkCid);

    return true;
}

bool bleLinkReceive(char* out, size_t outSize) {
    if (linkQueueCount == 0) {
        return false;
    }

    snprintf(out, outSize, "%s", linkQueue[0]);

    linkQueueCount--;
    memmove(linkQueue[0], linkQueue[1], linkQueueCount * sizeof(linkQueue[0]));

    return true;
}

void bleLinkClose() {
    if (linkState == BLE_LINK_IDLE || linkState == BLE_LINK_CLOSING) {
        return;
    }

    bool wasOpen = linkState == BLE_LINK_OPEN;
    linkSetState(BLE_LINK_CLOSING, BLE_LINK_CLOSE_TIMEOUT_MS);

    if (linkHandle == HCI_CON_HANDLE_INVALID) {
        gap_connect_cancel();
    }
    else if (!wasOpen) {
        linkDisconnect();
    }
    else if (!linkIsSending) {
        l2cap_disconnect(linkCid); // it follows the data already sent, while gap_disconnect() could discard them
    }
}

static void pollLinkTimeout() {
    if (linkState != BLE_LINK_CONNECTING && linkState != BLE_LINK_CLOSING) {
        return;
    }

    if (!time_reached(linkDeadline)) {
        return;
    }

    if (linkState == BLE_LINK_CONNECTING) {
        bleLinkClose();
    }
    else if (linkHandle == HCI_CON_HANDLE_INVALID) {
        linkEnd();
    }
    else {
        linkDisconnect();
    }
}

void blePoll() {
    if (!bleEnabledFlag) {
        return;
    }

    removeStaleBadges();
    pollLinkTimeout();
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
        linkState = BLE_LINK_IDLE;
        linkHandle = HCI_CON_HANDLE_INVALID;

        gap_advertisements_enable(0);
        gap_stop_scan();
        bleStop();

        nearbyBadgeCount = 0;
        linkQueueCount = 0;
    }

    bleEnabledFlag = enabled;
}
