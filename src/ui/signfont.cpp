#include "signfont.h"
#include "sevenseg.h"
#include "../fonts/orb10.h"
#include "../fonts/orb15.h"
#include "../fonts/orb24.h"
#include "../fonts/orb8.h"
#include "../fonts/orb12.h"
#include <cstring>

// Ink ascent and digit ink height of the generated faces (see gen_vlw output).
static int signAscent(int size)  { return size == SIGN_XS ? 8 : size == SIGN_SM ? 9 : size == SIGN_BAR ? 11 : size == SIGN_MD ? 13 : 20; }
static int signDigitH(int size)  { return size == SIGN_XS ? 6 : size == SIGN_SM ? 7 : size == SIGN_BAR ? 9 : size == SIGN_MD ? 11 : 17; }

void signBegin(TFT_eSPI &tft, int size) {
    tft.loadFont(size == SIGN_XS ? orb8 : size == SIGN_SM ? orb10
                 : size == SIGN_BAR ? orb12 : size == SIGN_MD ? orb15 : orb24);
}

void signEnd(TFT_eSPI &tft) {
    tft.unloadFont();
}

int signWidth(TFT_eSPI &tft, const char *s, int size) {
    signBegin(tft, size);
    int w = tft.textWidth(s);
    signEnd(tft);
    return w;
}

int signText(TFT_eSPI &tft, const char *s, int x, int y, int size,
             uint16_t fg, uint16_t bg) {
    signBegin(tft, size);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(x, y);
    tft.print(s);
    signEnd(tft);
    return w;
}

void signCenter(TFT_eSPI &tft, const char *s, int cx, int y, int size,
                uint16_t fg, uint16_t bg) {
    signBegin(tft, size);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
    signEnd(tft);
}

int signWidthTracked(TFT_eSPI &tft, const char *s, int size, int track) {
    signBegin(tft, size);
    int w = 0, n = 0;
    for (const char *p = s; *p; p++, n++) {
        char one[2] = { *p, '\0' };
        w += tft.textWidth(one);
    }
    signEnd(tft);
    return w + (n > 1 ? (n - 1) * track : 0);
}

int signTextTracked(TFT_eSPI &tft, const char *s, int x, int y, int size,
                    int track, uint16_t fg, uint16_t bg) {
    signBegin(tft, size);
    tft.setTextColor(fg, bg);
    const int x0 = x;
    int n = 0;
    for (const char *p = s; *p; p++, n++) {
        char one[2] = { *p, '\0' };
        tft.setCursor(x, y);
        tft.print(one);
        x += tft.textWidth(one) + track;
    }
    signEnd(tft);
    return x - x0 - (n > 0 ? track : 0);
}

static bool isDigit(char c) { return c >= '0' && c <= '9'; }

// A run of digits (and '.', ':', '-', '/') is drawn by the seven-segment
// renderer; anything else goes through the sign face.
static bool isSegChar(char c) {
    return isDigit(c) || c == '.' || c == ':' || c == '-' || c == '/';
}

static int runWidth(TFT_eSPI &tft, const char *s, int n, int size) {
    // Measure a digit run with the same geometry mixText draws with.
    char buf[24];
    if (n > (int)sizeof(buf) - 1) n = sizeof(buf) - 1;
    memcpy(buf, s, n);
    buf[n] = '\0';
    return sevenSegWidth(signDigitH(size), buf);
}

int mixWidth(TFT_eSPI &tft, const char *s, int size) {
    signBegin(tft, size);
    int w = 0;
    const int dh = signDigitH(size);
    while (*s) {
        if (isSegChar(*s)) {
            const char *start = s;
            while (*s && isSegChar(*s)) s++;
            w += runWidth(tft, start, (int)(s - start), size);
        } else {
            char one[2] = { *s, '\0' };
            w += tft.textWidth(one);
            s++;
        }
    }
    signEnd(tft);
    return w;
}

int mixText(TFT_eSPI &tft, const char *s, int x, int y, int size,
            uint16_t fg, uint16_t bg) {
    signBegin(tft, size);
    tft.setTextColor(fg, bg);
    const int dh = signDigitH(size);
    const int dy = signAscent(size) - dh;
    int cx = x;
    while (*s) {
        if (isSegChar(*s)) {
            const char *start = s;
            while (*s && isSegChar(*s)) s++;
            int n = (int)(s - start);
            char run[24];
            if (n > 23) n = 23;
            memcpy(run, start, n);
            run[n] = '\0';
            cx += sevenSegDraw(tft, run, cx, y + dy, dh, fg, bg);
        } else {
            tft.setCursor(cx, y);
            tft.print(*s);
            char one[2] = { *s, '\0' };
            cx += tft.textWidth(one);
            s++;
        }
    }
    signEnd(tft);
    return cx - x;
}

void mixCenter(TFT_eSPI &tft, const char *s, int cx, int y, int size,
               uint16_t fg, uint16_t bg) {
    int w = mixWidth(tft, s, size);
    mixText(tft, s, cx - w / 2, y, size, fg, bg);
}
