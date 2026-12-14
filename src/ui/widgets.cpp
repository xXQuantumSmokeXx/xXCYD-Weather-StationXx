#include "widgets.h"
#include "theme.h"
#include "../config/config.h"
#include "../modules/brightness.h"
#include "../fonts/num_hero.h"
#include "../fonts/num_mid.h"
#include <cstring>
#include <cstdio>

// Arm lengths for corner bracket ticks
#define TK_H  10   // horizontal arm
#define TK_V   6   // vertical arm

// The two small filled squares flanking the screen label, sitting on the topbar
// border line. They live at y = TOPBAR_H-5 .. TOPBAR_H-2, which is inside the
// strip drawTopbarTime() clears every minute — so both painters must draw them.
static void drawLabelTicks(TFT_eSPI &tft, int lx, int lw) {
    tft.fillRect(lx - 6,      TOPBAR_H - 5, 3, 4, g_themeColor);
    tft.fillRect(lx + lw + 3, TOPBAR_H - 5, 3, 4, g_themeColor);
}

void drawTopbar(TFT_eSPI &tft, const char *city, const char *screenLabel, const char *timeStr, bool wifiOk) {
    // One row past the border: an uncleared 1 px strip shows ghost text from the
    // previous page along the edge of the bar.
    tft.fillRect(0, 0, SCREEN_W, TOPBAR_H + 1, COL_BG);
    textBodyBegin(tft);

    // ── City — left, shifted inside corner bracket ────────────────────────
    // Drawn first so themed border elements on top cover any text overflow
    if (city && city[0]) {
        tft.setTextFont(FONT_MD);
        tft.setTextColor(COL_WHITE, COL_BG);
        tft.setCursor(TK_H + 3, 3);
        tft.print(city);
    }

    // ── Time — right, shifted inside corner bracket ───────────────────────
    tft.setTextFont(FONT_MD);
    int tw = tft.textWidth(timeStr);
    tft.setTextColor(COL_WHITE, COL_BG);
    int timeX = SCREEN_W - tw - TK_H - 3;
    if (timeX < 160) timeX = 160;   // prevent leftward collision with label
    tft.setCursor(timeX, 3);
    tft.print(timeStr);

    // ── Screen label — centered, white ─────────────────────────────────────
    if (screenLabel && screenLabel[0]) {
        tft.setTextFont(FONT_MD);
        tft.setTextColor(COL_WHITE, COL_BG);
        int lw = tft.textWidth(screenLabel);
        int lx = (SCREEN_W - lw) / 2;
        tft.setCursor(lx, 3);
        tft.print(screenLabel);
    }

    // ── Solid border at bottom of topbar ───────────────────────────────────
    tft.drawFastHLine(0, TOPBAR_H - 1, SCREEN_W, g_themeColor);

    // ── Corner bracket ticks — top-left and top-right ─────────────────────
    tft.drawFastHLine(0,              0, TK_H, g_themeColor);
    tft.drawFastVLine(0,              0, TK_V, g_themeColor);
    tft.drawFastHLine(SCREEN_W - TK_H, 0, TK_H, g_themeColor);
    tft.drawFastVLine(SCREEN_W - 1,    0, TK_V, g_themeColor);

    // ── Small filled squares flanking the label on the border line ────────
    if (screenLabel && screenLabel[0]) {
        int lw = tft.textWidth(screenLabel);
        int lx = (SCREEN_W - lw) / 2;
        drawLabelTicks(tft, lx, lw);
    }
    textBodyEnd(tft);
}

void drawBottombar(TFT_eSPI &tft, const char *label, int activeScreen, int totalScreens) {
    int y0 = SCREEN_H - BOTBAR_H;
    tft.fillRect(0, y0 - 1, SCREEN_W, BOTBAR_H + 1, COL_BG);
    textBodyBegin(tft);

    int my = y0 + BOTBAR_H / 2;

    // ── Navigation arrows — drawn first so border elements cover overflow ─
    tft.setTextFont(FONT_MD);
    int arrowW = tft.textWidth(">");

    uint16_t lCol = g_themeColor;  // always active — screens wrap around
    tft.setTextColor(lCol, COL_BG);
    tft.setCursor(TK_H + 2, my - 8);
    tft.print("<");

    int rarrowX = SCREEN_W - TK_H - 2 - arrowW;
    uint16_t rCol = g_themeColor;  // always active — screens wrap around
    tft.setTextColor(rCol, COL_BG);
    tft.setCursor(rarrowX, my - 8);
    tft.print(">");

    // ── Battery % — just left of right arrow ──────────────────────────────
    int batt = batteryPct();
    if (batt >= 0) {
        char bbuf[8];
        snprintf(bbuf, sizeof(bbuf), "%d%%", batt);
        tft.setTextFont(FONT_MD);
        int bw = tft.textWidth(bbuf);
        tft.setTextColor(COL_WHITE, COL_BG);
        tft.setCursor(rarrowX - bw - 4, my - 8);
        tft.print(bbuf);
    }

    // ── Page indicator dots or centered label ─────────────────────────────
    if (!label || !label[0]) {
        const int DS = 4, DG = 6;
        int total = totalScreens * DS + (totalScreens - 1) * DG;
        int dx = (SCREEN_W - total) / 2;
        int dy = my - DS / 2;
        for (int i = 0; i < totalScreens; i++) {
            // Plain circles, not the anti-aliased ones: TFT_eSPI's smooth
            // primitives end the SPI transaction themselves, which would break
            // the per-frame startWrite() batching for the rest of the page.
            if (i == activeScreen)
                tft.fillCircle(dx + DS / 2, dy + DS / 2, DS / 2, g_themeColor);
            else
                tft.drawCircle(dx + DS / 2, dy + DS / 2, DS / 2, COL_THEME_DIM);
            dx += DS + DG;
        }
    } else {
        // Split "Day, Mon DD, YYYY" → day-of-week left, rest centered
        const char *comma = strchr(label, ',');
        if (comma) {
            // Day-of-week — lower left, after the arrow
            char dayBuf[12];
            size_t dayLen = comma - label;
            if (dayLen > sizeof(dayBuf) - 1) dayLen = sizeof(dayBuf) - 1;
            memcpy(dayBuf, label, dayLen);
            dayBuf[dayLen] = '\0';

            tft.setTextFont(FONT_MD);
            tft.setTextColor(COL_WHITE, COL_BG);
            tft.setCursor(TK_H + 2 + arrowW + 6, my - 8);
            tft.print(dayBuf);

            // Rest of date ("Mon DD, YYYY") — centered
            const char *rest = comma + 2;  // skip ", "
            int rw = tft.textWidth(rest);
            tft.setCursor((SCREEN_W - rw) / 2, my - 8);
            tft.print(rest);
        } else {
            tft.setTextFont(FONT_MD);
            tft.setTextColor(COL_WHITE, COL_BG);
            int lw = tft.textWidth(label);
            tft.setCursor((SCREEN_W - lw) / 2, my - 8);
            tft.print(label);
        }
    }

    // ── Solid border at top of bottombar ──────────────────────────────────
    tft.drawFastHLine(0, y0, SCREEN_W, g_themeColor);

    // ── Corner bracket ticks — bottom-left and bottom-right ───────────────
    tft.drawFastHLine(0,              SCREEN_H - 1, TK_H, g_themeColor);
    tft.drawFastVLine(0,              SCREEN_H - TK_V, TK_V, g_themeColor);
    tft.drawFastHLine(SCREEN_W - TK_H, SCREEN_H - 1, TK_H, g_themeColor);
    tft.drawFastVLine(SCREEN_W - 1,    SCREEN_H - TK_V, TK_V, g_themeColor);
    textBodyEnd(tft);
}

void drawTopbarTime(TFT_eSPI &tft, const char *timeStr, const char *screenLabel) {
    // Clear right portion of topbar — label to right edge. Uses 155 to cover
    // any label width (widest is "SETTINGS" ~96px centered = ends ~208) while
    // leaving the city text on the far left untouched. The strip reaches down to
    // y=20, so it also erases the label ticks and the right corner bracket —
    // both are redrawn below.
    tft.fillRect(155, 0, SCREEN_W - 155, TOPBAR_H - 1, COL_BG);
    textBodyBegin(tft);

    // Redraw centered screen label
    if (screenLabel && screenLabel[0]) {
        tft.setTextFont(FONT_MD);
        tft.setTextColor(COL_WHITE, COL_BG);
        int lw = tft.textWidth(screenLabel);
        int lx = (SCREEN_W - lw) / 2;
        tft.setCursor(lx, 3);
        tft.print(screenLabel);
        drawLabelTicks(tft, lx, lw);
    }

    // Draw time — right side
    tft.setTextFont(FONT_MD);
    int tw = tft.textWidth(timeStr);
    tft.setTextColor(COL_WHITE, COL_BG);
    int timeX = SCREEN_W - tw - TK_H - 3;
    if (timeX < 160) timeX = 160;
    tft.setCursor(timeX, 3);
    tft.print(timeStr);

    // Redraw right-side corner ticks
    tft.drawFastHLine(SCREEN_W - TK_H, 0, TK_H, g_themeColor);
    tft.drawFastVLine(SCREEN_W - 1,    0, TK_V, g_themeColor);
    textBodyEnd(tft);
}

// ── Hero numerals ────────────────────────────────────────────────────────
// One loadFont/unloadFont pair per block: the smooth font overrides the bitmap
// font for every print() while loaded, so nothing else may be drawn inside.
void heroNumBegin(TFT_eSPI &tft, uint16_t fg, uint16_t bg) {
    tft.loadFont(num_hero);
    tft.setTextColor(fg, bg);
}

void heroNumEnd(TFT_eSPI &tft) {
    tft.unloadFont();
}

static void numAt(TFT_eSPI &tft, const char *s, int x, int y) {
    tft.setCursor(x, y);
    tft.print(s);
}

int heroNumDraw(TFT_eSPI &tft, const char *s, int x, int y,
                uint16_t fg, uint16_t bg, uint16_t glow) {
    int w = tft.textWidth(s);

    // Bloom-lite: four dim copies one pixel out. The anti-aliased edge of the
    // real glyph then sits inside a soft fringe instead of a hard edge.
    if (glow) {
        tft.setTextColor(glow, bg);
        numAt(tft, s, x - 1, y);
        numAt(tft, s, x + 1, y);
        numAt(tft, s, x, y - 1);
        numAt(tft, s, x, y + 1);
    }

    tft.setTextColor(fg, bg);
    numAt(tft, s, x, y);
    return w;
}

void drawMidNumUnit(TFT_eSPI &tft, const char *digits, bool degree,
                    int cx, int y, uint16_t fg, uint16_t bg) {
    tft.loadFont(num_mid);
    tft.setTextColor(fg, bg);
    int dw = tft.textWidth(digits);
    tft.unloadFont();

    const int UW = 7;                       // degree ring + gap
    int uw = degree ? UW : 0;
    int x  = cx - (dw + uw) / 2;

    tft.loadFont(num_mid);
    tft.setTextColor(fg, bg);
    tft.setCursor(x, y);
    tft.print(digits);
    tft.unloadFont();

    if (degree) tft.drawCircle(x + dw + 4, y + 5, 2, fg);
}

// ── Text helpers ─────────────────────────────────────────────────────────
// Body and label text use TFT_eSPI's built-in bitmap fonts. The anti-aliased
// Bahnschrift faces were tried at length and lost on the one thing that matters:
// at 12-16 px they read worse on this panel than the chunky bitmap fonts. The
// generated smooth fonts are kept for the NUMERALS only, where the size makes
// anti-aliasing read as quality.
//
// The wrappers stay so call sites do not care which family is behind them.
void textBodyBegin(TFT_eSPI &tft) { tft.setTextFont(FONT_MD); }
void textBodyEnd(TFT_eSPI &tft)   { (void)tft; }

int bodyY(int y) { return y; }

int bodyWidth(TFT_eSPI &tft, const char *s) {
    tft.setTextFont(FONT_MD);
    return tft.textWidth(s);
}

int bodyText(TFT_eSPI &tft, const char *s, int x, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_MD);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(x, y);
    tft.print(s);
    return w;
}

void bodyTextCenter(TFT_eSPI &tft, const char *s, int cx, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_MD);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
}

int bodyLargeWidth(TFT_eSPI &tft, const char *s) {
    tft.setTextFont(FONT_LG);
    return tft.textWidth(s);
}

int bodyLarge(TFT_eSPI &tft, const char *s, int x, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_LG);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(x, y);
    tft.print(s);
    return w;
}

void bodyLargeCenter(TFT_eSPI &tft, const char *s, int cx, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_LG);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
}

int smallWidth(TFT_eSPI &tft, const char *s) {
    tft.setTextFont(FONT_SM);
    return tft.textWidth(s);
}

int smallText(TFT_eSPI &tft, const char *s, int x, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_SM);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(x, y);
    tft.print(s);
    return w;
}

void smallTextCenter(TFT_eSPI &tft, const char *s, int cx, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_SM);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(cx - w / 2, y);
    tft.print(s);
}

void smallBegin(TFT_eSPI &tft) { tft.setTextFont(FONT_SM); }
void smallEnd(TFT_eSPI &tft)   { (void)tft; }

int tinyWidth(TFT_eSPI &tft, const char *s) {
    tft.setTextFont(FONT_SM);
    return tft.textWidth(s);
}

int tinyText(TFT_eSPI &tft, const char *s, int x, int y, uint16_t fg, uint16_t bg) {
    tft.setTextFont(FONT_SM);
    tft.setTextColor(fg, bg);
    int w = tft.textWidth(s);
    tft.setCursor(x, y);
    tft.print(s);
    return w;
}
