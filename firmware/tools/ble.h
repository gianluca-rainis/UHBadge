#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifndef UHBADGE_BLE
    #define UHBADGE_BLE

    #define BLE_MAX_NAME_LEN 20         // Limit of the badge name length
    #define BLE_MAX_NEARBY_BADGES 16    // Max number of nearby badges to track (for memory reasons)
    #define BLE_NEARBY_TIMEOUT_MS 60000 // Time to consider a badge "nearby" since last seen (in milliseconds)

    typedef struct {
        char name[BLE_MAX_NAME_LEN];
        int8_t rssi;            // power of the signal (->0 = strong)
        uint32_t lastSeenMs;    // timestamp from last advertising
    } NearbyBadge;

    #define BLE_MAX_DEVICES 32
    #define BLE_DEVICE_NAME_MAX_LEN 32
    #define BLE_ADDRESS_LEN 6

    typedef struct {
        uint8_t address[BLE_ADDRESS_LEN];
        char name[BLE_DEVICE_NAME_MAX_LEN]; // empty if the device does not say it
        int8_t rssi;
        bool isBadge;                       // true if it is another UHBadge
    } BleDevice;

    bool bleInit();
    bool bleStartAdvertising(const char* badgeName);
    bool bleStartScanning();

    // Lists every BLE device around, not only the UHBadges. Blocks for durationMs. Needs the Bluetooth enabled.
    int bleScanDevices(BleDevice* out, int maxCount, uint32_t durationMs);

    void blePoll();
    int bleGetNearbyBadges(NearbyBadge* out);
    bool bleIsEnabled();
    void bleSetEnabled(bool enabled);
#endif
