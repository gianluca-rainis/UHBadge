#include "firmware.h"

#include <stdint.h>
#include <stdbool.h>

#ifndef UHBADGE_EINK
    #define UHBADGE_EINK

    #define EINK_HEIGHT 296
    #define EINK_WIDTH 128
    #define EINK_BUF_SIZE ((EINK_WIDTH * EINK_HEIGHT) / 8)

    // Maximum timeout for waiting on the BUSY pin. A full refresh takes ~2.3s:
    // 10s leave margin but prevent a disconnected panel from blocking the firmware forever.
    #define EINK_BUSY_TIMEOUT_MS 10000

    // The display is connected to GPIO17 (SCL) and GPIO18 (SDA). On the RP2350, these two pins are NOT
    // SCK/MOSI of any hardware SPI block, so the SPI bus is generated via software, mode 0, MSB first.

    bool einkInit();
    void einkClear();
    void einkWriteFramebuffer(const uint8_t* buf);
    bool einkUpdate(bool partial); // false if the display did not finish in time
    void einkSyncOldRam(const uint8_t* buf);

    // Turns off the display controller; the image stays visible. The next einkWriteFramebuffer() wakes it up.
    void einkSleep();
    bool einkWaitBusy();
#endif
