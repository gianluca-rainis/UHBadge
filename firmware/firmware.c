#include "firmware.h"
#include "ui/eink.h"
#include "ui/ui.h"
#include "tools/sdStructure.h"
#include "tools/nfc.h"
#include "tools/radio.h"
#include "tools/settings.h"
#include "tools/wifi.h"
#include "tools/ble.h"
#include "tools/contactExchange.h"
#include "tools/console.h"
#include "tools/crashGuard.h"
#include "hardware/gpio.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <stdlib.h>

static void startDisplay() {
    if (crashGuardIsBlocked(CRASH_GUARD_DISPLAY)) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_DISPLAY);

    einkInit();
    einkClear();

    crashGuardLeave(previousParts);
}

static void startSd() {
    if (crashGuardIsBlocked(CRASH_GUARD_SD)) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_SD);

    sdStructureInit();

    crashGuardLeave(previousParts);
}

static void startNfc() {
    if (crashGuardIsBlocked(CRASH_GUARD_NFC)) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_NFC);

    // If the chip does not answer, the contacts screen shows ERR when you try to send something
    nfcInit();

    crashGuardLeave(previousParts);
}

// The identifier of the badge comes from the radio module, which could be still off
static void readBadgeId() {
    if (crashGuardIsBlocked(CRASH_GUARD_BADGE_ID)) {
        return;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_BADGE_ID);

    watchdog_update();
    radioInit(RADIO_USER_SETUP);
    radioRelease(RADIO_USER_SETUP);
    watchdog_update();

    crashGuardLeave(previousParts);
}

static void pollRadios() {
    int wifiPart = wifiIsEnabled() ? CRASH_GUARD_WIFI : 0;
    int bluetoothPart = bleIsEnabled() ? CRASH_GUARD_BLUETOOTH : 0;
    int previousParts = crashGuardEnter(wifiPart | bluetoothPart);

    radioPoll();

    crashGuardEnter(wifiPart);
    wifiPoll();
    wifiAutoConnectPoll();

    crashGuardEnter(bluetoothPart);
    blePoll();
    contactExchangePoll();

    crashGuardLeave(previousParts);
}

static void pollNfc() {
    int previousParts = crashGuardEnter(CRASH_GUARD_NFC);

    nfcPoll();

    crashGuardLeave(previousParts);
}

static bool pollSd() {
    if (crashGuardIsBlocked(CRASH_GUARD_SD)) {
        return false;
    }

    int previousParts = crashGuardEnter(CRASH_GUARD_SD);
    bool hasChanged = sdStructurePoll();

    crashGuardLeave(previousParts);

    return hasChanged;
}

/* 
    This function is runned only once at the start of the program.
*/
void setup() {
    bool restartedByWatchdog = watchdog_enable_caused_reboot(); // to be read before enabling it again

    crashGuardInit(restartedByWatchdog);

    watchdog_enable(WATCHDOG_TIMEOUT_MS, true);

    stdio_init_all();
    gpio_pull_up(GPIO_EXPANSION_2); // UART RX: without the pull up a disconnected pin would be read as random input

    // Initialize the GPIO pins
    gpio_init(GPIO_SD_CLK);
    gpio_set_dir(GPIO_SD_CLK, GPIO_OUT);
    gpio_init(GPIO_SD_CMD);
    gpio_set_dir(GPIO_SD_CMD, GPIO_OUT);

    gpio_init(GPIO_UP);
    gpio_set_dir(GPIO_UP, GPIO_IN);
    gpio_pull_up(GPIO_UP);
    gpio_init(GPIO_DOWN);
    gpio_set_dir(GPIO_DOWN, GPIO_IN);
    gpio_pull_up(GPIO_DOWN);
    gpio_init(GPIO_LEFT);
    gpio_set_dir(GPIO_LEFT, GPIO_IN);
    gpio_pull_up(GPIO_LEFT);
    gpio_init(GPIO_RIGHT);
    gpio_set_dir(GPIO_RIGHT, GPIO_IN);
    gpio_pull_up(GPIO_RIGHT);
    gpio_init(GPIO_CONFIRM);
    gpio_set_dir(GPIO_CONFIRM, GPIO_IN);
    gpio_pull_up(GPIO_CONFIRM);

    gpio_init(GPIO_NFC_SDA);
    gpio_set_dir(GPIO_NFC_SDA, GPIO_IN);
    gpio_init(GPIO_NFC_SCL);
    gpio_set_dir(GPIO_NFC_SCL, GPIO_IN);
    gpio_init(GPIO_NFC_GPO);
    gpio_set_dir(GPIO_NFC_GPO, GPIO_IN);

    gpio_init(GPIO_E_INK_BUSY);
    gpio_set_dir(GPIO_E_INK_BUSY, GPIO_IN);
    gpio_init(GPIO_E_INK_RST);
    gpio_set_dir(GPIO_E_INK_RST, GPIO_OUT);
    gpio_init(GPIO_E_INK_DC);
    gpio_set_dir(GPIO_E_INK_DC, GPIO_OUT);
    gpio_init(GPIO_E_INK_CS);
    gpio_set_dir(GPIO_E_INK_CS, GPIO_OUT);
    gpio_init(GPIO_E_INK_SCL);
    gpio_set_dir(GPIO_E_INK_SCL, GPIO_OUT);
    gpio_init(GPIO_E_INK_SDA);
    gpio_set_dir(GPIO_E_INK_SDA, GPIO_OUT);

    gpio_init(GPIO_SD_DAT0);
    gpio_set_dir(GPIO_SD_DAT0, GPIO_IN);
    gpio_init(GPIO_SD_DAT1);
    gpio_set_dir(GPIO_SD_DAT1, GPIO_IN);
    gpio_init(GPIO_SD_DAT2);
    gpio_set_dir(GPIO_SD_DAT2, GPIO_IN);
    gpio_init(GPIO_SD_DAT3);
    gpio_set_dir(GPIO_SD_DAT3, GPIO_IN);

    gpio_init(GPIO_PI_RADIO_MODULE_WLON_BTON);
    gpio_set_dir(GPIO_PI_RADIO_MODULE_WLON_BTON, GPIO_OUT);
    gpio_init(GPIO_PI_RADIO_MODULE_DI_DO_NIRQ);
    gpio_set_dir(GPIO_PI_RADIO_MODULE_DI_DO_NIRQ, GPIO_IN);
    gpio_init(GPIO_PI_RADIO_MODULE_CS);
    gpio_set_dir(GPIO_PI_RADIO_MODULE_CS, GPIO_OUT);

    gpio_init(GPIO_PI_RADIO_MODULE_SCLK);
    gpio_set_dir(GPIO_PI_RADIO_MODULE_SCLK, GPIO_OUT);

    // Expansion pins - decomment for use. Should be commented if not used.
    // The pins 1 and 2 are used by the serial console: to use them disable the stdio UART in CMakeLists.txt.
    /* 
        * gpio_init(GPIO_EXPANSION_1);
        * gpio_set_dir(GPIO_EXPANSION_1, GPIO_OUT);
        * gpio_init(GPIO_EXPANSION_2);
        * gpio_set_dir(GPIO_EXPANSION_2, GPIO_OUT);
        * gpio_init(GPIO_EXPANSION_3);
        * gpio_set_dir(GPIO_EXPANSION_3, GPIO_OUT);
        * gpio_init(GPIO_EXPANSION_4);
        * gpio_set_dir(GPIO_EXPANSION_4, GPIO_OUT);
        * gpio_init(GPIO_EXPANSION_ADC0);
        * gpio_set_dir(GPIO_EXPANSION_ADC0, GPIO_IN);
        * gpio_init(GPIO_EXPANSION_ADC1);
        * gpio_set_dir(GPIO_EXPANSION_ADC1, GPIO_IN);
    */

    buttonsInit();

    startDisplay();
    startSd();
    startNfc();

    uiInit();

    consoleInit(restartedByWatchdog);

    settingsRestore();
    readBadgeId();
}

/* 
    This function is runned in a loop after the setup function.
*/
void loop() {
    watchdog_update();

    crashGuardPoll();

    pollRadios();
    pollNfc();

    if (pollSd()) {
        settingsRestore();
        uiRequestRedraw(false);
    }

    uiUpdate();

    consolePoll(20);
}
