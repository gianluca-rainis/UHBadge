#include "crashGuard.h"
#include "hardware/structs/powman.h"
#include "hardware/structs/watchdog.h"
#include "pico/stdlib.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define CRASH_GUARD_MAGIC 0x55484743
#define CRASH_GUARD_ALL_PARTS ((1 << CRASH_GUARD_PART_COUNT) - 1)

typedef struct {
    uint32_t magic;
    uint32_t runningParts;
    uint32_t watchedParts;
    uint32_t blockedParts;
    uint32_t crashes[CRASH_GUARD_PART_COUNT];
    uint32_t unknownCrashes;
    uint32_t checksum;
} CrashMemory;

// Not cleared at the start: it keeps its content through a restart. The SD could be the part that crashes.
static CrashMemory __uninitialized_ram(memory);

static uint32_t watchStartMs = 0;
static bool isStable = false;

static uint32_t nowMs() {
    return to_ms_since_boot(get_absolute_time());
}

static uint32_t computeChecksum() {
    const uint32_t* words = (const uint32_t*)&memory;
    uint32_t checksum = 0;

    for (size_t i = 0; i < offsetof(CrashMemory, checksum) / sizeof(uint32_t); i++) {
        checksum = checksum * 31 + words[i];
    }

    return checksum;
}

static void saveMemory() {
    memory.checksum = computeChecksum();
}

static bool wasCrash(bool restartedByWatchdog) {
    if (memory.magic != CRASH_GUARD_MAGIC || memory.checksum != computeChecksum()) {
        return false;
    }

    if (restartedByWatchdog) {
        return true;
    }

    // The watchdog is also used to restart after a new firmware has been loaded
    if (watchdog_hw->reason != 0) {
        return false;
    }

    // A part can use so much current that the supply fails. If nothing was running, it was simply disconnected
    bool hasLostPower = (powman_hw->chip_reset & (POWMAN_CHIP_RESET_HAD_BOR_BITS | POWMAN_CHIP_RESET_HAD_POR_BITS)) != 0;

    return hasLostPower && (memory.runningParts | memory.watchedParts) != 0;
}

static uint32_t findSuspects() {
    if ((memory.runningParts & memory.watchedParts) != 0) {
        return memory.runningParts & memory.watchedParts;
    }

    // While it is starting, a radio is certainly the cause, even if the other one has just started
    if ((memory.runningParts & (CRASH_GUARD_WIFI | CRASH_GUARD_BLUETOOTH)) != 0 || memory.watchedParts == 0) {
        return memory.runningParts;
    }

    return memory.watchedParts;
}

static void recordCrash() {
    uint32_t suspects = findSuspects();

    if (suspects == 0) {
        memory.unknownCrashes++;

        if (memory.unknownCrashes >= CRASH_GUARD_MAX_UNKNOWN_CRASHES) {
            memory.blockedParts = CRASH_GUARD_ALL_PARTS;
        }

        return;
    }

    for (int i = 0; i < CRASH_GUARD_PART_COUNT; i++) {
        if ((suspects & (1 << i)) == 0) {
            continue;
        }

        memory.crashes[i]++;

        if (memory.crashes[i] >= CRASH_GUARD_MAX_CRASHES) {
            memory.blockedParts |= 1 << i;
        }
    }
}

void crashGuardInit(bool restartedByWatchdog) {
    if (wasCrash(restartedByWatchdog)) {
        recordCrash();
    }
    else {
        memset(&memory, 0, sizeof(memory));
        memory.magic = CRASH_GUARD_MAGIC;
    }

    memory.runningParts = 0;
    memory.watchedParts = 0;

    saveMemory();
}

void crashGuardPoll() {
    if (memory.watchedParts != 0 && nowMs() - watchStartMs > CRASH_GUARD_WATCH_MS) {
        memory.watchedParts = 0;
        saveMemory();
    }

    if (!isStable && nowMs() > CRASH_GUARD_STABLE_MS) {
        isStable = true;

        memset(memory.crashes, 0, sizeof(memory.crashes));
        memory.unknownCrashes = 0;
        saveMemory();
    }
}

int crashGuardEnter(int parts) {
    int previousParts = memory.runningParts;

    memory.runningParts = parts;
    saveMemory();

    return previousParts;
}

void crashGuardLeave(int previousParts) {
    memory.runningParts = previousParts;
    saveMemory();
}

void crashGuardWatch(CrashGuardPart part) {
    watchStartMs = nowMs();
    memory.watchedParts |= part;
    saveMemory();
}

bool crashGuardIsBlocked(CrashGuardPart part) {
    return (memory.blockedParts & part) != 0;
}

void crashGuardAllow(CrashGuardPart part) {
    if (!crashGuardIsBlocked(part)) {
        return;
    }

    memory.blockedParts &= ~part;

    for (int i = 0; i < CRASH_GUARD_PART_COUNT; i++) {
        if ((part & (1 << i)) != 0) {
            memory.crashes[i] = CRASH_GUARD_MAX_CRASHES - 1;
        }
    }

    saveMemory();
}

const char* crashGuardGetName(CrashGuardPart part) {
    switch (part) {
        case CRASH_GUARD_DISPLAY:
            return "display";

        case CRASH_GUARD_SD:
            return "SD";

        case CRASH_GUARD_NFC:
            return "NFC";

        case CRASH_GUARD_WIFI:
            return "WiFi";

        case CRASH_GUARD_BLUETOOTH:
            return "Bluetooth";

        case CRASH_GUARD_BADGE_ID:
            return "badge name";

        default:
            return "";
    }
}
