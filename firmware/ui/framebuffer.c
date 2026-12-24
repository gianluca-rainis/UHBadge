#include "framebuffer.h"
#include "font.h"

#include <string.h>

#define ROW_BYTES (EINK_WIDTH / 8)

static uint8_t buffer[EINK_BUF_SIZE];

void fbClear() {
    memset(buffer, 0xFF, EINK_BUF_SIZE);
}

const uint8_t* fbGetBuffer() {
    return buffer;
}

void fbSetPixel(int x, int y, int color) {
    if (x < 0 || x >= EINK_WIDTH || y < 0 || y >= EINK_HEIGHT) {
        return;
    }

    int byteIndex = y * ROW_BYTES + (x / 8);
    uint8_t mask = 0x80 >> (x % 8);

    if (color == FB_BLACK) {
        buffer[byteIndex] &= ~mask;
    }
    else {
        buffer[byteIndex] |= mask;
    }
}

int fbGetPixel(int x, int y) {
    if (x < 0 || x >= EINK_WIDTH || y < 0 || y >= EINK_HEIGHT) {
        return FB_WHITE;
    }

    int byteIndex = y * ROW_BYTES + (x / 8);
    uint8_t mask = 0x80 >> (x % 8);

    return (buffer[byteIndex] & mask) ? FB_WHITE : FB_BLACK;
}

void fbDrawHline(int x, int y, int w, int color) {
    for (int i = 0; i < w; i++) {
        fbSetPixel(x + i, y, color);
    }
}

void fbDrawVline(int x, int y, int h, int color) {
    for (int i = 0; i < h; i++) {
        fbSetPixel(x, y + i, color);
    }
}

void fbDrawRect(int x, int y, int w, int h, bool filled, int color) {
    if (filled) {
        for (int row = 0; row < h; row++) {
            fbDrawHline(x, y + row, w, color);
        }
    }
    else {
        fbDrawHline(x, y, w, color);
        fbDrawHline(x, y + h - 1, w, color);
        fbDrawVline(x, y, h, color);
        fbDrawVline(x + w - 1, y, h, color);
    }
}

// Returns the next character and moves text after it.
static uint32_t readCodepoint(const char** text) {
    const unsigned char* p = (const unsigned char*)*text;
    int extraBytes = 0;
    uint32_t codepoint = p[0];

    if (p[0] >= 0xF0 && p[0] <= 0xF4) {
        extraBytes = 3;
        codepoint = p[0] & 0x07;
    }
    else if (p[0] >= 0xE0 && p[0] <= 0xEF) {
        extraBytes = 2;
        codepoint = p[0] & 0x0F;
    }
    else if (p[0] >= 0xC2 && p[0] <= 0xDF) {
        extraBytes = 1;
        codepoint = p[0] & 0x1F;
    }

    for (int i = 1; i <= extraBytes; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *text += 1;

            return p[0];
        }

        codepoint = codepoint << 6 | (p[i] & 0x3F);
    }

    *text += 1 + extraBytes;

    return codepoint;
}

// The font has only uppercase letters.
static uint32_t toUppercase(uint32_t c) {
    if (c >= 'a' && c <= 'z') {
        return c - 0x20;
    }

    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) {
        return c - 0x20;
    }

    if (c == 0xFF) {
        return 0x178;
    }

    if (c == 0x131) { // dotless i
        return 'I';
    }

    // In these ranges uppercase and lowercase alternate, starting from an even or from an odd code
    if ((c >= 0x100 && c <= 0x137) || (c >= 0x14A && c <= 0x177) || (c >= 0x218 && c <= 0x21B)) {
        return c & ~1u;
    }

    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) {
        return (c - 1) | 1;
    }

    return c;
}

static bool isZeroWidth(uint32_t c) {
    return (c >= 0x300 && c <= 0x36F) || (c >= 0x200B && c <= 0x200D) || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF;
}

static FontMark markFromCombining(uint32_t c) {
    for (size_t i = 1; i < FONT_MARK_COUNT; i++) {
        if (FONT_MARKS[i].combining == c) {
            return i;
        }
    }

    return MARK_NONE;
}

// Reads what takes one position on the display: a character and the marks that follow it.
static uint32_t readPosition(const char** text, FontMark* mark) {
    uint32_t codepoint = toUppercase(readCodepoint(text));

    *mark = MARK_NONE;

    for (size_t i = 0; i < sizeof(FONT_ACCENTED) / sizeof(FONT_ACCENTED[0]); i++) {
        if (FONT_ACCENTED[i].codepoint == codepoint) {
            codepoint = FONT_ACCENTED[i].letter;
            *mark = FONT_ACCENTED[i].mark;
            break;
        }
    }

    while (**text != '\0') {
        const char* next = *text;
        uint32_t following = readCodepoint(&next);

        if (!isZeroWidth(following)) {
            break;
        }

        if (*mark == MARK_NONE) {
            *mark = markFromCombining(following);
        }

        *text = next;
    }

    return codepoint;
}

static const uint8_t* findGlyph(uint32_t codepoint) {
    if (codepoint >= FONT_FIRST_CHAR && codepoint <= FONT_LAST_CHAR) {
        return FONT[codepoint - FONT_FIRST_CHAR];
    }

    for (size_t i = 0; i < sizeof(FONT_SYMBOLS) / sizeof(FONT_SYMBOLS[0]); i++) {
        if (FONT_SYMBOLS[i].codepoint == codepoint) {
            return FONT_SYMBOLS[i].columns;
        }
    }

    return FONT_UNKNOWN;
}

static void drawColumns(int x, int y, const uint8_t* columns, int color) {
    for (int col = 0; col < FB_FONT_WIDTH; col++) {
        for (int row = 0; row < 8; row++) {
            if (columns[col] & (1 << row)) {
                fbSetPixel(x + col, y + row, color);
            }
        }
    }
}

static void drawPosition(int x, int y, uint32_t codepoint, FontMark mark, int color) {
    const FontMarkShape* shape = &FONT_MARKS[mark];
    uint8_t columns[FB_FONT_WIDTH];

    memcpy(columns, findGlyph(codepoint), sizeof(columns));

    if (shape->row < 0) {
        // The letter is made one row shorter (its second row is removed), to keep it apart from the accent
        for (int col = 0; col < FB_FONT_WIDTH; col++) {
            columns[col] = (columns[col] & 0x7C) | ((columns[col] & 0x01) << 1);
        }
    }

    drawColumns(x, y, columns, color);
    drawColumns(x, y + shape->row, shape->columns, color);
}

int fbDrawChar(int x, int y, char c, int color) {
    drawPosition(x, y, toUppercase((unsigned char)c), MARK_NONE, color);

    return FB_FONT_WIDTH + 1; // Space between characters
}

int fbTextLength(const char* text) {
    int length = 0;
    FontMark mark;

    while (*text != '\0') {
        readPosition(&text, &mark);
        length++;
    }

    return length;
}

const char* fbTextAdvance(const char* text, int positions) {
    FontMark mark;

    while (positions > 0 && *text != '\0') {
        readPosition(&text, &mark);
        positions--;
    }

    return text;
}

void fbDrawText(int x, int y, const char* text, int color, int wrap_width) {
    int cursorX = x;
    int cursorY = y;

    while (*text != '\0') {
        FontMark mark;
        uint32_t codepoint = readPosition(&text, &mark);

        if (codepoint == '\n') {
            cursorX = x;
            cursorY += FB_LINE_HEIGHT;

            continue;
        }

        if (codepoint >= 0x20) {
            drawPosition(cursorX, cursorY, codepoint, mark, color);
        }

        cursorX += FB_FONT_WIDTH + 1;

        if (wrap_width > 0 && (cursorX - x) >= wrap_width) {
            cursorX = x;
            cursorY += FB_LINE_HEIGHT;
        }
    }
}

void fbDrawBitmap(int x, int y, int w, int h, const uint8_t* bitmap, int color) {
    int rowBytes = (w + 7) / 8;

    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            int byteIndex = row * rowBytes + (col / 8);
            uint8_t mask = 0x80 >> (col % 8);

            if (bitmap[byteIndex] & mask) {
                fbSetPixel(x + col, y + row, color);
            }
        }
    }
}

void fbDrawBitmapCircular(int cx, int cy, int diameter, const uint8_t* bitmap, int color) {
    int radius = diameter / 2;
    int rowBytes = (diameter + 7) / 8;

    for (int row = 0; row < diameter; row++) {
        for (int col = 0; col < diameter; col++) {
            int dx = col - radius;
            int dy = row - radius;

            if (dx * dx + dy * dy > radius * radius) {
                continue;
            }

            int byteIndex = row * rowBytes + (col / 8);
            uint8_t mask = 0x80 >> (col % 8);

            if (bitmap[byteIndex] & mask) {
                fbSetPixel(cx - radius + col, cy - radius + row, color);
            }
        }
    }
}
