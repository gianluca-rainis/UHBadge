#include <stdbool.h>

#ifndef UHBADGE_CRASH_GUARD
    #define UHBADGE_CRASH_GUARD

    #define CRASH_GUARD_MAX_CRASHES 2          // crashes in a row before a part is not started anymore
    #define CRASH_GUARD_MAX_UNKNOWN_CRASHES 3  // the same, when it is not clear which part is the cause
    #define CRASH_GUARD_WATCH_MS 30000         // for this long after its start, a radio is the first suspect
    #define CRASH_GUARD_STABLE_MS 600000       // without crashes for this long, the previous ones are forgotten

    // What the badge starts by itself, and could therefore make it restart forever. They can be combined.
    typedef enum {
        CRASH_GUARD_DISPLAY = 1 << 0,
        CRASH_GUARD_SD = 1 << 1,
        CRASH_GUARD_NFC = 1 << 2,
        CRASH_GUARD_WIFI = 1 << 3,
        CRASH_GUARD_BLUETOOTH = 1 << 4,
        CRASH_GUARD_BADGE_ID = 1 << 5
    } CrashGuardPart;

    #define CRASH_GUARD_PART_COUNT 6

    // Finds out if the last restart was a crash and which part caused it.
    // With RUN, a new firmware or the power disconnected, everything is allowed again.
    void crashGuardInit(bool restartedByWatchdog);

    // To be called from the main loop.
    void crashGuardPoll();

    // The code between these two calls uses the given parts. crashGuardLeave() needs the value returned by crashGuardEnter().
    int crashGuardEnter(int parts);
    void crashGuardLeave(int previousParts);

    // A radio can also crash the badge a little after its start, while something else is running.
    void crashGuardWatch(CrashGuardPart part);

    bool crashGuardIsBlocked(CrashGuardPart part);

    // The user wants to try again. If it crashes once more, it is blocked again.
    void crashGuardAllow(CrashGuardPart part);

    const char* crashGuardGetName(CrashGuardPart part);
#endif
