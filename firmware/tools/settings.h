#include <stdbool.h>

#ifndef UHBADGE_SETTINGS
    #define UHBADGE_SETTINGS

    // Turn on or off WiFi and Bluetooth and remember the choice on the SD for the next start.
    // They return false if the radio does not answer.
    bool settingsSetWifi(bool enabled);
    bool settingsSetBluetooth(bool enabled);

    // Choose if WiFi and Bluetooth are always turned on, or never, when the badge starts, whatever was on before.
    // Nothing changes until then. They return false if the choice could not be saved on the SD.
    bool settingsSetWifiAuto(bool enabled);
    bool settingsSetBluetoothAuto(bool enabled);

    // Description of what happens at the start: "always on", "always off" or "as it was left"
    const char* settingsGetWifiStart();
    const char* settingsGetBluetoothStart();

    // Turns on what was on before the restart, or what was chosen with settingsSet...Auto(). If the user has never turned the WiFi on or off,
    // it is turned on when a saved network has "autoConnect": true.
    // What has crashed the badge repeatedly is not turned on.
    void settingsRestore();
#endif
