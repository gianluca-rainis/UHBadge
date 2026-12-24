/* 
    * Pinout:
    * 
    * GPIO0 - Expansion Pin (used as UART TX by the serial console)
    * GPIO1 - Expansion Pin (used as UART RX by the serial console)
    * GPIO2 - Expansion Pin
    * GPIO3 - Expansion Pin
    * GPIO4 - SD CLK
    * GPIO5 - SD CMD
    * GPIO6 - UP (0 if pressed, need pull up)
    * GPIO7 - DOWN (0 if pressed, need pull up)
    * GPIO8 - LEFT (0 if pressed, need pull up)
    * GPIO9 - RIGHT (0 if pressed, need pull up)
    * GPIO10 - NFC SDA
    * GPIO11 - NFC SCL
    * GPIO12 - NFC GPO
    * GPIO13 - E-INK BUSY
    * GPIO14 - E-INK RST (Active Low)
    * GPIO15 - E-INK D/C (Active Low)
    * GPIO16 - E-INK CS (Active Low)
    * GPIO17 - E-INK SCL
    * GPIO18 - E-INK SDA
    * GPIO19 - SD DAT0
    * GPIO20 - SD DAT1
    * GPIO21 - SD DAT2
    * GPIO22 - SD DAT3
    * GPIO23 - Pi Radio Module WL_ON + BT_ON
    * GPIO24 - Pi Radio Module DI + DO + nIRQ
    * GPIO25 - Pi Radio Module CS
    * GPIO26/ADC0 - Expansion Pin
    * GPIO27/ADC1 - Expansion Pin
    * GPIO28/ADC2 - CONFIRM (0 if pressed, need pull up)
    * GPIO29/ADC3 - Pi Radio Module SCLK
*/

#include "firmware.h"
#include <stdbool.h>

int main() {
    setup();

    while (true)
    {
        loop();
    }

    return 0;
}
