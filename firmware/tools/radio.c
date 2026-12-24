#include "radio.h"
#include "pico/cyw43_arch.h"

static bool ready = false;
static int users = 0;

bool radioInit(RadioUser user) {
    if (!ready) {
        ready = cyw43_arch_init() == 0;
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

void radioPoll() {
    if (ready) {
        cyw43_arch_poll();
    }
}
