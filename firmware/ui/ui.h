#include "tools/buttons.h"
#include "framebuffer.h"

#include <stdio.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#ifndef UHBADGE_UI
    #define UHBADGE_UI

    #define MENU_ROWS 4
    #define MENU_COLS 2
    #define MENU_VISIBLE (MENU_ROWS * MENU_COLS)

    // Partial refreshes leave ghosting on the e-ink: after this many, the next redraw is a full refresh (~2.3s)
    #define UI_MAX_PARTIAL_REFRESHES 10

    #define UI_DISPLAY_SLEEP_MS 10000 // time without redraws after which the display controller is turned off

    #define LIST_LINE_HEIGHT 12
    #define LIST_MAX_LINE_CHARS ((EINK_WIDTH - 8) / (FB_FONT_WIDTH + 1))
    #define LIST_TEXT_MAX_LEN 128

    #define BADGE_IMAGE_DIAMETER 48
    #define BADGE_IMAGE_BUF_SIZE ((BADGE_IMAGE_DIAMETER * ((BADGE_IMAGE_DIAMETER + 7) / 8)) + 2)

    typedef struct {
        const char* name;
        const uint8_t* icon;

        void (*open)();
    } App;

    typedef enum {
        SCREEN_BADGE,           // Main badge screen
        SCREEN_CONTACT,         // Contact information screen
        SCREEN_SETTINGS,        // Settings screen
        SCREEN_GITHUB,          // GitHub profile screen - powered by GitHub API
        SCREEN_GITHUB_STATS,    // GitHub statistics screen - powered by GitHub API
        SCREEN_GITHUB_TROPHIES, // GitHub trophies screen - powered by GitHub API
        SCREEN_APPS_MENU,       // Applications menu screen
        SCREEN_EXCHANGE         // Contact exchange with a nearby badge: it opens by itself
    } ScreenId;

    void uiInit();
    void uiUpdate();
    void uiGoToScreen(ScreenId screen);

    // Draws the current screen again at the next uiUpdate(). Use fullRefresh if something else was drawn on the display.
    void uiRequestRedraw(bool fullRefresh);
#endif
