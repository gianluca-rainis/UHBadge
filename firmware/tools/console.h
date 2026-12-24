#include <stdbool.h>
#include <stdint.h>

#ifndef UHBADGE_CONSOLE
    #define UHBADGE_CONSOLE

    // Serial console on USB and on the UART (GPIO0 = TX, GPIO1 = RX, 115200 baud). Type "help" for the commands.

    void consoleInit(bool restartedByWatchdog);

    // Reads the input for durationMs and runs at most one command. It replaces the sleep of the main loop.
    void consolePoll(uint32_t durationMs);
#endif
