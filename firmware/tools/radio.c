#include "radio.h"
#include "pico/cyw43_arch.h"

#include <string.h>

static bool ready = false;
static int users = 0;
static uint8_t bluetoothAddress[6];
static bool addressIsKnown = false;

bool radioInit(RadioUser user) {
    if (!ready) {
        ready = cyw43_arch_init() == 0;

        if (ready) {
            cyw43_hal_get_mac(CYW43_HAL_MAC_WLAN0, bluetoothAddress);
            bluetoothAddress[5]++; // the driver gives to the Bluetooth the address after the one of the WiFi
            addressIsKnown = true;
        }
    }

    if (ready) {
        users |= user;
    }

    return ready;
}

void radioRelease(RadioUser user) {
    users &= ~user;

    if (ready && users == 0) {
        cyw43_arch_deinit(); // it also cuts the power of the chip (WL_ON and BT_ON low)
        ready = false;
    }
}

bool radioGetBluetoothAddress(uint8_t* out) {
    if (addressIsKnown) {
        memcpy(out, bluetoothAddress, sizeof(bluetoothAddress));
    }

    return addressIsKnown;
}

void radioPoll() {
    if (ready) {
        cyw43_arch_poll();
    }
}
