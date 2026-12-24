#include "eink.h"

#include <stdint.h>
#include <stdbool.h>

#ifndef UHBADGE_FRAMEBUFFER
    #define UHBADGE_FRAMEBUFFER

    #define FB_WHITE 0
    #define FB_BLACK 1
    #define FB_FONT_WIDTH  5
    #define FB_FONT_HEIGHT 7
    #define FB_LINE_HEIGHT 10 // leaves room for the accents

    void fbClear();

    const uint8_t* fbGetBuffer();

    void fbSetPixel(int x, int y, int color);
    int fbGetPixel(int x, int y);

    void fbDrawHline(int x, int y, int w, int color);
    void fbDrawVline(int x, int y, int h, int color);
    void fbDrawRect(int x, int y, int w, int h, bool filled, int color);
    int fbDrawChar(int x, int y, char c, int color);

    // The text is UTF-8: accented letters and symbols take more than one byte but only one position on the display.
    // The accents are drawn in the 2 rows above the letter, the cedilla in the 2 rows below.
    int fbTextLength(const char* text);                         // number of positions
    const char* fbTextAdvance(const char* text, int positions); // where the text continues after the given positions
    void fbDrawText(int x, int y, const char* text, int color, int wrap_width);
    void fbDrawBitmap(int x, int y, int w, int h, const uint8_t* bitmap, int color);
    void fbDrawBitmapCircular(int cx, int cy, int diameter, const uint8_t* bitmap, int color);
#endif
