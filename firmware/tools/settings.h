#include <stdbool.h>

#ifndef UHBADGE_SETTINGS
    #define UHBADGE_SETTINGS

    // Turn on or off WiFi and Bluetooth and remember the choice on the SD for the next start.
    // They return false if the radio does not answer.
    bool settingsSetWifi(bool enabled);
    bool settingsSetBluetooth(bool enabled);

    // Turns on what was on before the restart. If the user has never turned the WiFi on or off,
    // it is turned on when a saved network has "autoConnect": true.
    // What has crashed the badge repeatedly is not turned on.
    void settingsRestore();
#endif
