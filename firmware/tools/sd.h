#include "firmware.h"

#include <stdint.h>
#include <stdbool.h>

#ifndef UHBADGE_SD
    #define UHBADGE_SD

    // GPIO4 = SPI0 RX, GPIO5 = SPI0 CSn, GPIO19 = SPI0 TX
    #define SD_PIN_SCK GPIO_SD_CLK
    #define SD_PIN_MOSI GPIO_SD_CMD     // CMD line = card DI
    #define SD_PIN_MISO GPIO_SD_DAT0    // DAT0 line = card DO
    #define SD_PIN_CS GPIO_SD_DAT3      // DAT3 line = card CS

    #define SD_BLOCK_SIZE 512

    bool sdSpiInit();
    bool sdSpiIsBlockAddressed();
    bool sdSpiReadBlock(uint32_t lba, uint8_t* buf);
    bool sdSpiWriteBlock(uint32_t lba, const uint8_t* buf);
#endif
