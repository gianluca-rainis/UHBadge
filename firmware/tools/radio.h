#include <stdbool.h>

#ifndef UHBADGE_RADIO
    #define UHBADGE_RADIO

    typedef enum {
        RADIO_USER_WIFI = 1 << 0,
        RADIO_USER_BLE = 1 << 1
    } RadioUser;

    // WiFi and Bluetooth share the same chip (Radio Module 2) and the same driver, so it must be initialized only once.
    // Returns true if the driver is ready. The chip stays on until every user has released it.
    bool radioInit(RadioUser user);

    // The Bluetooth stack must be already stopped when the last user releases the radio.
    void radioRelease(RadioUser user);

    // Runs the pending work of WiFi, lwIP and BTstack. Must be called often from the main loop.
    void radioPoll();
#endif
