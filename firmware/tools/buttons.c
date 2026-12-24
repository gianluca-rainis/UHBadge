#include "buttons.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"

#define BUTTONS_DEBOUNCE_US 30000

static const uint buttonPins[] = { GPIO_UP, GPIO_DOWN, GPIO_LEFT, GPIO_RIGHT, GPIO_CONFIRM };

static volatile bool wasPressed[NUM_BANK0_GPIOS];
static uint32_t lastChangeUs[NUM_BANK0_GPIOS];

// The contacts bounce both when pressed and when released: only an edge after a quiet period is a real one
static void onButtonEdge(uint pin, uint32_t events) {
    uint32_t now = time_us_32();

    if ((events & GPIO_IRQ_EDGE_FALL) != 0 && now - lastChangeUs[pin] > BUTTONS_DEBOUNCE_US) {
        bool isRelease = (events & GPIO_IRQ_EDGE_RISE) != 0 && gpio_get(pin);

        if (!isRelease) {
            wasPressed[pin] = true;
        }
    }

    lastChangeUs[pin] = now;
}

void buttonsInit() {
    for (size_t i = 0; i < sizeof(buttonPins) / sizeof(buttonPins[0]); i++) {
        gpio_set_irq_enabled_with_callback(buttonPins[i], GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true, onButtonEdge);
    }
}

static bool takePress(uint pin) {
    if (!wasPressed[pin]) {
        return false;
    }

    wasPressed[pin] = false;

    return true;
}

bool buttonUpPressed() {
    return takePress(GPIO_UP);
}

bool buttonDownPressed() {
    return takePress(GPIO_DOWN);
}

bool buttonLeftPressed() {
    return takePress(GPIO_LEFT);
}

bool buttonRightPressed() {
    return takePress(GPIO_RIGHT);
}

bool buttonConfirmPressed() {
    return takePress(GPIO_CONFIRM);
}
