#include <stdbool.h>

#ifndef UHBADGE_RADIO
    #define UHBADGE_RADIO

    // Pi Radio Module 2 init, returns true if the driver is ready. If called again after a success, it does nothing.
    bool radioInit();

    // Runs the work of WiFi, lwIP and BTstack. Must be called often.
    void radioPoll();
#endif
