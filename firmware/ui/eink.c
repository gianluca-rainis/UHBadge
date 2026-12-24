#include "eink.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#include <string.h>

// SSD1680 commands
#define CMD_DRIVER_OUTPUT_CTRL 0x01
#define CMD_DATA_ENTRY_MODE 0x11
#define CMD_SW_RESET 0x12
#define CMD_TEMP_SENSOR_CTRL 0x18
#define CMD_MASTER_ACTIVATION 0x20
#define CMD_DISPLAY_UPDATE_CTRL1 0x21
#define CMD_DISPLAY_UPDATE_CTRL2 0x22
#define CMD_WRITE_RAM_BW 0x24
#define CMD_WRITE_RAM_OLD 0x26
#define CMD_SET_RAM_X_ADDR 0x44
#define CMD_SET_RAM_Y_ADDR 0x45
#define CMD_SET_RAM_X_COUNTER 0x4E
#define CMD_SET_RAM_Y_COUNTER 0x4F
#define CMD_SLEEP 0x10
#define CMD_BORDER_WAVEFORM 0x3C

// Values of 0x22 (update sequence)
#define UPDATE_FULL 0xF7    // full refresh
#define UPDATE_PARTIAL 0xFF // partial refresh

static const uint8_t* lastBuf = NULL;

static bool isAsleep = false;
static uint8_t shownImage[EINK_BUF_SIZE]; // what is on the display now: the partial refresh after a sleep needs it

// --- SPI software (way 0: low clock, data read on rising front, MSB first) ---

static inline void einkClockDelay() {
    busy_wait_at_least_cycles(6); // ~40ns with 150MHz
}

static inline void einkSpiWriteByte(uint8_t byte) {
    for (int bit = 7; bit >= 0; bit--) {
        gpio_put(GPIO_E_INK_SDA, (byte >> bit) & 1);
        einkClockDelay();
        gpio_put(GPIO_E_INK_SCL, 1);
        einkClockDelay();
        gpio_put(GPIO_E_INK_SCL, 0);
    }
}

static inline void einkCsLow() {
    gpio_put(GPIO_E_INK_CS, 0);
}

static inline void einkCsHigh() {
    gpio_put(GPIO_E_INK_CS, 1);
}

static inline void einkDcCmd() {
    gpio_put(GPIO_E_INK_DC, 0);
}

static inline void einkDcData() {
    gpio_put(GPIO_E_INK_DC, 1);
}

static void einkSendCmd(uint8_t cmd) {
    einkDcCmd();

    einkCsLow();
    einkSpiWriteByte(cmd);
    einkCsHigh();
}

static void einkSendData(uint8_t data) {
    einkDcData();

    einkCsLow();
    einkSpiWriteByte(data);
    einkCsHigh();
}

static void einkSendDataBuf(const uint8_t* buf, size_t len) {
    einkDcData();

    einkCsLow();

    for (size_t i = 0; i < len; i++) {
        einkSpiWriteByte(buf[i]);
    }

    einkCsHigh();
}

// BUSY: high = busy, low = ready
bool einkWaitBusy() {
    absolute_time_t deadline = make_timeout_time_ms(EINK_BUSY_TIMEOUT_MS);

    while (gpio_get(GPIO_E_INK_BUSY)) {
        if (absolute_time_diff_us(get_absolute_time(), deadline) <= 0) {
            return false;
        }

        watchdog_update();
        sleep_ms(1);
    }

    return true;
}

static bool einkReset() {
    gpio_put(GPIO_E_INK_RST, 1);
    sleep_ms(20);

    gpio_put(GPIO_E_INK_RST, 0);
    sleep_ms(5);

    gpio_put(GPIO_E_INK_RST, 1);
    sleep_ms(20);

    return einkWaitBusy();
}

static void einkSetWindow(uint16_t x_start, uint16_t x_end, uint16_t y_start, uint16_t y_end) {
    einkSendCmd(CMD_SET_RAM_X_ADDR);
    einkSendData((x_start >> 3) & 0xFF);
    einkSendData((x_end >> 3) & 0xFF);

    einkSendCmd(CMD_SET_RAM_Y_ADDR);
    einkSendData(y_start & 0xFF);
    einkSendData((y_start >> 8) & 0xFF);
    einkSendData(y_end & 0xFF);
    einkSendData((y_end >> 8) & 0xFF);
}

static void einkSetCursor(uint16_t x, uint16_t y) {
    einkSendCmd(CMD_SET_RAM_X_COUNTER);
    einkSendData((x >> 3) & 0xFF);

    einkSendCmd(CMD_SET_RAM_Y_COUNTER);
    einkSendData(y & 0xFF);
    einkSendData((y >> 8) & 0xFF);
}

static void einkWake() {
    isAsleep = false;

    einkInit(); // only the hardware reset ends the deep sleep
    einkSyncOldRam(shownImage);
}

void einkWriteFramebuffer(const uint8_t* buf) {
    if (isAsleep) {
        einkWake();
    }

    einkSetWindow(0, EINK_WIDTH - 1, 0, EINK_HEIGHT - 1);
    einkSetCursor(0, 0);

    einkSendCmd(CMD_WRITE_RAM_BW);
    einkSendDataBuf(buf, EINK_BUF_SIZE);

    lastBuf = buf;
}

void einkSyncOldRam(const uint8_t* buf) {
    einkSetWindow(0, EINK_WIDTH - 1, 0, EINK_HEIGHT - 1);
    einkSetCursor(0, 0);

    einkSendCmd(CMD_WRITE_RAM_OLD);
    einkSendDataBuf(buf, EINK_BUF_SIZE);
}

void einkClear() {
    // static: einkWriteFramebuffer() remember the pointer and should not remain attached to a stack buffer
    static uint8_t blank[EINK_BUF_SIZE];

    memset(blank, 0xFF, sizeof(blank)); // 0xFF = white

    einkWriteFramebuffer(blank);
    einkUpdate(false);

    lastBuf = NULL;
}

void einkSleep() {
    if (isAsleep) {
        return;
    }

    einkSendCmd(CMD_SLEEP);
    einkSendData(0x01);

    isAsleep = true;
}

bool einkInit() {
    // The SPI bus is software: SCL/SDA are simple GPIO outputs
    gpio_init(GPIO_E_INK_SCL);
    gpio_set_dir(GPIO_E_INK_SCL, GPIO_OUT);
    gpio_put(GPIO_E_INK_SCL, 0); // Clock at rest low (mode 0)

    gpio_init(GPIO_E_INK_SDA);
    gpio_set_dir(GPIO_E_INK_SDA, GPIO_OUT);
    gpio_put(GPIO_E_INK_SDA, 0);

    gpio_init(GPIO_E_INK_CS);
    gpio_set_dir(GPIO_E_INK_CS, GPIO_OUT);
    gpio_put(GPIO_E_INK_CS, 1);

    gpio_init(GPIO_E_INK_DC);
    gpio_set_dir(GPIO_E_INK_DC, GPIO_OUT);
    gpio_put(GPIO_E_INK_DC, 1);

    gpio_init(GPIO_E_INK_RST);
    gpio_set_dir(GPIO_E_INK_RST, GPIO_OUT);
    gpio_put(GPIO_E_INK_RST, 1);

    gpio_init(GPIO_E_INK_BUSY);
    gpio_set_dir(GPIO_E_INK_BUSY, GPIO_IN);

    bool ok = einkReset();

    einkSendCmd(CMD_SW_RESET);
    ok = einkWaitBusy() && ok;

    einkSendCmd(CMD_DRIVER_OUTPUT_CTRL);
    einkSendData((EINK_HEIGHT - 1) & 0xFF);
    einkSendData(((EINK_HEIGHT - 1) >> 8) & 0xFF);
    einkSendData(0x00);

    einkSendCmd(CMD_DATA_ENTRY_MODE);
    einkSendData(0x03);

    einkSetWindow(0, EINK_WIDTH - 1, 0, EINK_HEIGHT - 1);

    einkSendCmd(CMD_BORDER_WAVEFORM);
    einkSendData(0x05);

    einkSendCmd(CMD_TEMP_SENSOR_CTRL);
    einkSendData(0x80); // Internal temperature sensor ON

    // Display update control 1: second byte (0x80) select the source output mode S8-S167,
    // required by the SSD1680 2.9" 128x296. Without the image isn't displayed correctly.
    einkSendCmd(CMD_DISPLAY_UPDATE_CTRL1);
    einkSendData(0x00);
    einkSendData(0x80);

    einkSetCursor(0, 0);
    ok = einkWaitBusy() && ok;

    return ok;
}

bool einkUpdate(bool partial) {
    if (partial) {
        einkSendCmd(CMD_BORDER_WAVEFORM);
        einkSendData(0x80);

        einkSendCmd(CMD_DISPLAY_UPDATE_CTRL2);
        einkSendData(UPDATE_PARTIAL);
    }
    else {
        // The full refresh starts from a reference: the old RAM is aligned
        // with the image that's going to be displayed, so the next partial
        // refresh can be done correctly.
        if (lastBuf != NULL) {
            einkSyncOldRam(lastBuf);
        }

        einkSendCmd(CMD_BORDER_WAVEFORM);
        einkSendData(0x05);

        einkSendCmd(CMD_DISPLAY_UPDATE_CTRL2);
        einkSendData(UPDATE_FULL);
    }

    einkSendCmd(CMD_MASTER_ACTIVATION);
    
    bool finished = einkWaitBusy();

    if (partial && lastBuf != NULL) {
        einkSyncOldRam(lastBuf);
    }

    if (lastBuf != NULL) {
        memcpy(shownImage, lastBuf, sizeof(shownImage));
    }

    return finished;
}
