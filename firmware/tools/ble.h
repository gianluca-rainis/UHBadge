#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stddef.h>

#ifndef UHBADGE_BLE
    #define UHBADGE_BLE

    #define BLE_MAX_NAME_LEN 20         // Limit of the badge name length
    #define BLE_MAX_NEARBY_BADGES 16    // Max number of nearby badges to track (for memory reasons)
    #define BLE_NEARBY_TIMEOUT_MS 60000 // Time to consider a badge "nearby" since last seen (in milliseconds)

    #define BLE_ADDRESS_LEN 6
    #define BLE_BADGE_ID_LEN 9 // 8 letters and the terminator

    typedef struct {
        uint8_t address[BLE_ADDRESS_LEN];
        uint8_t addressType;
        char name[BLE_MAX_NAME_LEN];
        bool wantsExchange;     // its owner has accepted to exchange the contacts
        int8_t rssi;            // power of the signal (->0 = strong)
        uint32_t lastSeenMs;    // timestamp from last advertising
    } NearbyBadge;

    #define BLE_MAX_DEVICES 32
    #define BLE_DEVICE_NAME_MAX_LEN 32

    typedef struct {
        uint8_t address[BLE_ADDRESS_LEN];
        char name[BLE_DEVICE_NAME_MAX_LEN]; // empty if the device does not say it
        int8_t rssi;
        bool isBadge;                       // true if it is another UHBadge
    } BleDevice;

    #define BLE_LINK_MESSAGE_MAX_LEN 1024
    #define BLE_LINK_QUEUE_LEN 3

    typedef enum {
        BLE_LINK_IDLE,
        BLE_LINK_CONNECTING,
        BLE_LINK_OPEN,
        BLE_LINK_CLOSING
    } BleLinkState;

    bool bleInit();
    bool bleStartAdvertising(const char* badgeName);
    bool bleStartScanning();

    // Lists every BLE device around, not only the UHBadges. Blocks for durationMs. Needs the Bluetooth enabled.
    int bleScanDevices(BleDevice* out, int maxCount, uint32_t durationMs);

    void bleGetAddress(uint8_t* out);

    // Unique name of a badge, obtained from its address: it never changes, and every badge
    // can work out the one of the others. out must have room for BLE_BADGE_ID_LEN characters.
    void bleGetBadgeId(const uint8_t* address, char* out);

    // The one of this badge, also with the Bluetooth off. Returns false if the radio module has never answered.
    bool bleGetOwnBadgeId(char* out);

    // Tells the badges around that the user has accepted an exchange.
    void bleSetExchangeWanted(bool wanted);

    // Encrypted link with another badge, one at a time, to exchange text messages. The connections of the other
    // badges are accepted automatically. While the link is in use, the badge does not advertise and does not scan.
    bool bleLinkConnect(const uint8_t* address, uint8_t addressType);
    BleLinkState bleLinkGetState();
    const uint8_t* bleLinkGetPeerAddress();
    bool bleLinkSend(const char* text); // false if the link is not open or the previous message is still being sent
    bool bleLinkReceive(char* out, size_t outSize); // false if there are no messages
    void bleLinkClose(); // the message being sent is completed

    void blePoll();
    int bleGetNearbyBadges(NearbyBadge* out);
    bool bleIsEnabled();
    void bleSetEnabled(bool enabled);
#endif
