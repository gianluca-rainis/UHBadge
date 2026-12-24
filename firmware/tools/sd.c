#include "sd.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

#define CMD0 0      // GO_IDLE_STATE
#define CMD8 8      // SEND_IF_COND
#define CMD13 13    // SEND_STATUS
#define CMD16 16    // SET_BLOCKLEN
#define CMD17 17    // READ_SINGLE_BLOCK
#define CMD24 24    // WRITE_BLOCK
#define CMD55 55    // APP_CMD (before ACMD41)
#define CMD58 58    // READ_OCR
#define ACMD41 41   // SD_SEND_OP_COND (after CMD55)

#define SD_INIT_DELAY_CYCLES 190
#define SD_FAST_DELAY_CYCLES 0

#define SD_CMD0_ATTEMPTS 10
#define SD_INIT_TIMEOUT_MS 2000
#define SD_READ_TIMEOUT_MS 300
#define SD_WRITE_TIMEOUT_MS 600

static bool blockAddressed = false;
static bool cardReady = false;
static uint32_t delayCycles = SD_INIT_DELAY_CYCLES;

static inline void sdClockDelay() {
    if (delayCycles > 0) {
        busy_wait_at_least_cycles(delayCycles);
    }
}

static inline void sdCsLow() {
    gpio_put(SD_PIN_CS, 0);
}

static inline void sdCsHigh() {
    gpio_put(SD_PIN_CS, 1);
}

// SPI mode 0: clock idle low, data changes while the clock is low, sampled on the rising edge, MSB first.
static uint8_t sdSpiXfer(uint8_t out) {
    uint8_t in = 0;

    for (int bit = 7; bit >= 0; bit--) {
        gpio_put(SD_PIN_MOSI, (out >> bit) & 1);
        sdClockDelay();

        gpio_put(SD_PIN_SCK, 1);
        sdClockDelay();

        in = (uint8_t)((in << 1) | (gpio_get(SD_PIN_MISO) ? 1 : 0));

        gpio_put(SD_PIN_SCK, 0);
    }

    return in;
}

static void sdSpiIdleClocks(int n) {
    for (int i = 0; i < n; i++) {
        sdSpiXfer(0xFF);
    }
}

// Waits until the card releases the DO line (it holds it low while busy).
static bool sdWaitReady(uint32_t timeoutMs) {
    absolute_time_t deadline = make_timeout_time_ms(timeoutMs);

    do {
        if (sdSpiXfer(0xFF) == 0xFF) {
            return true;
        }
    } while (absolute_time_diff_us(get_absolute_time(), deadline) > 0);

    return false;
}

static bool sdWaitToken(uint8_t token, uint32_t timeoutMs) {
    absolute_time_t deadline = make_timeout_time_ms(timeoutMs);

    do {
        if (sdSpiXfer(0xFF) == token) {
            return true;
        }
    } while (absolute_time_diff_us(get_absolute_time(), deadline) > 0);

    return false;
}

// Sends a command and returns the R1 response (0xFF if the card never answered). CS is handled by the caller.
static uint8_t sdSendCmd(uint8_t cmd, uint32_t arg, uint8_t crc) {
    sdSpiXfer(0x40 | cmd);
    sdSpiXfer((arg >> 24) & 0xFF);
    sdSpiXfer((arg >> 16) & 0xFF);
    sdSpiXfer((arg >> 8) & 0xFF);
    sdSpiXfer(arg & 0xFF);
    sdSpiXfer(crc);

    uint8_t response = 0xFF;

    for (int i = 0; i < 10; i++) {
        response = sdSpiXfer(0xFF);

        if ((response & 0x80) == 0) { // bit 7 = 0
            break;
        }
    }

    return response;
}

static uint8_t sdSendAcmd(uint8_t acmd, uint32_t arg) {
    sdSendCmd(CMD55, 0, 0x01); // APP_CMD before ACMD

    return sdSendCmd(acmd, arg, 0x01);
}

bool sdSpiInit() {
    delayCycles = SD_INIT_DELAY_CYCLES;
    blockAddressed = false;
    cardReady = false;

    gpio_init(SD_PIN_SCK);
    gpio_set_dir(SD_PIN_SCK, GPIO_OUT);
    gpio_put(SD_PIN_SCK, 0);

    gpio_init(SD_PIN_MOSI);
    gpio_set_dir(SD_PIN_MOSI, GPIO_OUT);
    gpio_put(SD_PIN_MOSI, 1);

    gpio_init(SD_PIN_MISO);
    gpio_set_dir(SD_PIN_MISO, GPIO_IN);
    gpio_pull_up(SD_PIN_MISO);

    gpio_init(SD_PIN_CS);
    gpio_set_dir(SD_PIN_CS, GPIO_OUT);
    sdCsHigh();

    // DAT1 and DAT2 are not used in SPI mode: pulled up, never driven low.
    gpio_init(GPIO_SD_DAT1);
    gpio_set_dir(GPIO_SD_DAT1, GPIO_IN);
    gpio_pull_up(GPIO_SD_DAT1);
    gpio_init(GPIO_SD_DAT2);
    gpio_set_dir(GPIO_SD_DAT2, GPIO_IN);
    gpio_pull_up(GPIO_SD_DAT2);

    sleep_ms(10); // power-up time

    sdSpiIdleClocks(10); // at least 74 clocks with CS high

    uint8_t r1 = 0xFF;

    for (int attempt = 0; attempt < SD_CMD0_ATTEMPTS; attempt++) {
        sdCsLow();

        r1 = sdSendCmd(CMD0, 0, 0x95);

        sdCsHigh();
        sdSpiIdleClocks(1);

        if (r1 == 0x01) { // idle state
            break;
        }

        sleep_ms(5);
    }

    if (r1 != 0x01) {
        return false; // no card, or the card does not answer
    }

    sdCsLow();

    r1 = sdSendCmd(CMD8, 0x000001AA, 0x87);

    bool isV2 = (r1 == 0x01);

    if (isV2) {
        uint8_t r7[4];

        for (int i = 0; i < 4; i++) {
            r7[i] = sdSpiXfer(0xFF);
        }

        if (r7[2] != 0x01 || r7[3] != 0xAA) { // voltage range / echo pattern mismatch
            sdCsHigh();

            return false;
        }
    }

    uint32_t acmdArg = isV2 ? (1UL << 30) : 0; // HCS: host supports SDHC/SDXC
    absolute_time_t deadline = make_timeout_time_ms(SD_INIT_TIMEOUT_MS);

    do {
        r1 = sdSendAcmd(ACMD41, acmdArg);

        if (r1 == 0x00) {
            break;
        }

        sleep_ms(2);
    } while (absolute_time_diff_us(get_absolute_time(), deadline) > 0);

    if (r1 != 0x00) {
        sdCsHigh();

        return false;
    }

    if (isV2) {
        r1 = sdSendCmd(CMD58, 0, 0x01);

        if (r1 == 0x00) {
            uint8_t ocr0 = sdSpiXfer(0xFF);

            sdSpiXfer(0xFF);
            sdSpiXfer(0xFF);
            sdSpiXfer(0xFF);

            blockAddressed = (ocr0 & 0x40) != 0; // bit 30 of the OCR = CCS (Card Capacity Status)
        }
    }

    if (!blockAddressed) {
        // Standard capacity cards: make sure the block length is 512 bytes
        if (sdSendCmd(CMD16, SD_BLOCK_SIZE, 0x01) != 0x00) {
            sdCsHigh();

            return false;
        }
    }

    sdCsHigh();
    sdSpiIdleClocks(1);

    delayCycles = SD_FAST_DELAY_CYCLES;
    cardReady = true;

    return true;
}

bool sdSpiDetect() {
    delayCycles = SD_INIT_DELAY_CYCLES;
    cardReady = false;

    sdSpiIdleClocks(10); // at least 74 clocks with CS high

    sdCsLow();
    uint8_t r1 = sdSendCmd(CMD0, 0, 0x95);
    sdCsHigh();
    sdSpiIdleClocks(1);

    return r1 == 0x01;
}

bool sdSpiIsAlive() {
    if (!cardReady) {
        return false;
    }

    sdCsLow();

    bool ok = sdWaitReady(SD_READ_TIMEOUT_MS) && sdSendCmd(CMD13, 0, 0x01) == 0x00;

    sdSpiXfer(0xFF); // second byte of the response

    sdCsHigh();
    sdSpiIdleClocks(1);

    return ok;
}

bool sdSpiIsBlockAddressed() {
    return blockAddressed;
}

bool sdSpiReadBlock(uint32_t lba, uint8_t* buf) {
    uint32_t addr = blockAddressed ? lba : lba * SD_BLOCK_SIZE;

    sdCsLow();

    if (!sdWaitReady(SD_READ_TIMEOUT_MS)) {
        sdCsHigh();

        return false;
    }

    if (sdSendCmd(CMD17, addr, 0x01) != 0x00) {
        sdCsHigh();

        return false;
    }

    if (!sdWaitToken(0xFE, SD_READ_TIMEOUT_MS)) {
        sdCsHigh();

        return false;
    }

    for (int i = 0; i < SD_BLOCK_SIZE; i++) {
        buf[i] = sdSpiXfer(0xFF);
    }

    sdSpiXfer(0xFF); // CRC, ignored (CRC checking is off in SPI mode)
    sdSpiXfer(0xFF);

    sdCsHigh();
    sdSpiIdleClocks(1);

    return true;
}

bool sdSpiWriteBlock(uint32_t lba, const uint8_t* buf) {
    uint32_t addr = blockAddressed ? lba : lba * SD_BLOCK_SIZE;

    sdCsLow();

    if (!sdWaitReady(SD_WRITE_TIMEOUT_MS)) {
        sdCsHigh();

        return false;
    }

    if (sdSendCmd(CMD24, addr, 0x01) != 0x00) {
        sdCsHigh();

        return false;
    }

    sdSpiXfer(0xFE); // start block token

    for (int i = 0; i < SD_BLOCK_SIZE; i++) {
        sdSpiXfer(buf[i]);
    }

    sdSpiXfer(0xFF); // dummy CRC
    sdSpiXfer(0xFF);

    uint8_t dataResponse = sdSpiXfer(0xFF);

    if ((dataResponse & 0x1F) != 0x05) { // 0bxxx00101 = data accepted
        sdCsHigh();

        return false;
    }

    bool ok = sdWaitReady(SD_WRITE_TIMEOUT_MS); // the card holds DO low while it programs the block

    sdCsHigh();
    sdSpiIdleClocks(1);

    return ok;
}
