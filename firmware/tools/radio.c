#include "radio.h"
#include "pico/cyw43_arch.h"

static bool ready = false;

bool radioInit() {
    if (!ready) {
        ready = cyw43_arch_init() == 0;
    }

    return ready;
}

void radioPoll() {
    if (ready) {
        cyw43_arch_poll();
    }
}
