#include "firmware.h"

#ifndef UHBADGE_BUTTONS
    #define UHBADGE_BUTTONS

    // The presses are recorded by an interrupt, so they are not lost while the display is refreshing.
    void buttonsInit();

    // Return true once for every press, even if the button has already been released.
    // More presses of the same button between two calls count as one.
    bool buttonUpPressed();
    bool buttonDownPressed();
    bool buttonLeftPressed();
    bool buttonRightPressed();
    bool buttonConfirmPressed();
#endif
