#include <stdbool.h>
#include <stdint.h>

#ifndef UHBADGE_RADIO
    #define UHBADGE_RADIO

    typedef enum {
        RADIO_USER_WIFI = 1 << 0,
        RADIO_USER_BLE = 1 << 1,
        RADIO_USER_SETUP = 1 << 2 // only to read the address at the start
    } RadioUser;

    // WiFi and Bluetooth share the same chip (Radio Module 2) and the same driver, so it must be initialized only once.
    // Returns true if the driver is ready. The chip stays on until every user has released it.
    bool radioInit(RadioUser user);

    // The Bluetooth stack must be already stopped when the last user releases the radio.
    void radioRelease(RadioUser user);

    // Bluetooth address of the badge (6 bytes), assigned in the factory. Available also with the radio off,
    // but only after it has been on once: otherwise returns false.
    bool radioGetBluetoothAddress(uint8_t* out);

    // Runs the pending work of WiFi, lwIP and BTstack. Must be called often from the main loop.
    void radioPoll();
#endif
