#include "radio.h"
#include "pico/cyw43_arch.h"

#include <string.h>

static bool ready = false;
static int users = 0;
static uint8_t bluetoothAddress[6];
static bool addressIsKnown = false;

static void readAddress() {
    uint8_t request[20] = "cur_etheraddr"; // the answer is written here too

    // cyw43_arch_init() leaves the chip off: the first command turns it on, and only then the driver knows the address
    if (cyw43_ioctl(&cyw43_state, CYW43_IOCTL_GET_VAR, sizeof(request), request, CYW43_ITF_STA) != 0) {
        return;
    }

    cyw43_hal_get_mac(CYW43_HAL_MAC_WLAN0, bluetoothAddress);
    bluetoothAddress[5]++; // the driver gives to the Bluetooth the address after the one of the WiFi
    addressIsKnown = true;
}

bool radioInit(RadioUser user) {
    if (!ready) {
        ready = cyw43_arch_init() == 0;

        if (ready && !addressIsKnown) {
            readAddress();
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
