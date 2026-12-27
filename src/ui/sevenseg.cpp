#include "sevenseg.h"
#include "theme.h"
#include <math.h>

// Seven segments, rendered as bevelled bars. Mask bits: A B C D E F G.
enum { SA = 1, SB = 2, SC = 4, SD = 8, SE = 16, SF = 32, SG = 64 };

static const uint8_t SEG[10] = {
    SA | SB | SC | SD | SE | SF,           // 0
    SB | SC,                               // 1
    SA | SB | SG | SE | SD,                // 2
    SA | SB | SG | SC | SD,                // 3
    SF | SG | SB | SC,                     // 4
    SA | SF | SG | SC | SD,                // 5
    SA | SF | SG | SE | SC | SD,           // 6
    SA | SB | SC,                          // 7
    SA | SB | SC | SD | SE | SF | SG,      // 8
    SA | SB | SC | SD | SF | SG,           // 9
};

static void hseg(TFT_eSPI &tft, int x0, int x1, int y, int t, uint16_t col) {
    if (x1 - x0 < 2) { tft.drawFastHLine(x0, y, x1 - x0 + 1, col); return; }
    int hh = t / 2;
    if (hh < 1) { tft.drawFastHLine(x0, y, x1 - x0 + 1, col); return; }
    tft.fillRect(x0 + hh, y, x1 - x0 - 2 * hh + 1, t, col);
    tft.fillTriangle(x0, y + hh, x0 + hh, y, x0 + hh, y + t - 1, col);
    tft.fillTriangle(x1, y + hh, x1 - hh, y, x1 - hh, y + t - 1, col);
}

static void vseg(TFT_eSPI &tft, int x, int y0, int y1, int t, uint16_t col) {
    if (y1 - y0 < 2) { tft.drawFastVLine(x + t / 2, y0, y1 - y0 + 1, col); return; }
    int hh = t / 2;
    if (hh < 1) { tft.drawFastVLine(x, y0, y1 - y0 + 1, col); return; }
    tft.fillRect(x, y0 + hh, t, y1 - y0 - 2 * hh + 1, col);
    tft.fillTriangle(x + hh, y0, x, y0 + hh, x + t - 1, y0 + hh, col);
    tft.fillTriangle(x + hh, y1, x, y1 - hh, x + t - 1, y1 - hh, col);
}

// Segment stroke: proportional for the big readouts, but 1 px below ~15 px so
// the small digits (stat values) stay readable instead of filling in.
static int segT(int h) { int t = (h * 11) / 100; return t < 1 ? 1 : t; }
static int segW(int h) { return (h * 58) / 100; }
static int segGap(int h) { int g = h / 16; return g < 2 ? 2 : g; }

// `in` shrinks every segment by that many pixels on all sides (0 = full size).
static void drawDigit(TFT_eSPI &tft, char ch, int x, int y, int h, uint16_t col,
                      int in = 0) {
    const int t = segT(h);
    const int w = segW(h);
    if (ch == ' ') return;

    if (ch == ':') {
        int s = t;
        tft.fillRect(x + in, y + h * 30 / 100 + in, s - 2 * in, s - 2 * in, col);
        tft.fillRect(x + in, y + h * 62 / 100 + in, s - 2 * in, s - 2 * in, col);
        return;
    }
    if (ch == '.') {
        int s = t;
        tft.fillRect(x + in, y + h - s + in, s - 2 * in, s - 2 * in, col);
        return;
    }
    if (ch == '/') {
        // One slanted stroke across the middle of the digit box.
        const int x0 = x + w / 6, run = w - w / 3 - t;
        for (int r = in; r < h - in; r++)
            tft.drawFastHLine(x0 + run - r * run / (h - 1) + in, y + r, t - 2 * in, col);
        return;
    }
    if (ch != '-' && (ch < '0' || ch > '9')) return;

    // A minus is the middle bar alone; without it -5 read as 5.
    const uint8_t m = ch == '-' ? (uint8_t)SG : SEG[ch - '0'];
    const int ymid = y + h / 2;
    const int bx0 = x + t / 2 + in;
    const int bx1 = x + w - t / 2 - in;
    const int ti = t - 2 * in;

    if (m & SA) hseg(tft, bx0, bx1, y + in, ti, col);
    if (m & SG) hseg(tft, bx0, bx1, y + (h - t) / 2 + in, ti, col);
    if (m & SD) hseg(tft, bx0, bx1, y + h - t + in, ti, col);
    if (m & SF) vseg(tft, x + in, y + t / 2 + in, ymid - t / 2 - 1 - in, ti, col);
    if (m & SB) vseg(tft, x + w - t + in, y + t / 2 + in, ymid - t / 2 - 1 - in, ti, col);
    if (m & SE) vseg(tft, x + in, ymid + t / 2 + 1 + in, y + h - t / 2 - in, ti, col);
    if (m & SC) vseg(tft, x + w - t + in, ymid + t / 2 + 1 + in, y + h - t / 2 - in, ti, col);
}

int sevenSegWidth(int h, const char *s) {
    int w = 0;
    const int t = segT(h);
    const int gap = segGap(h);
    for (const char *p = s; *p; ++p) {
        if (*p == ' ' || *p == '.') w += t + gap;
        else if (*p == ':')          w += t + gap;
        else                          w += segW(h) + gap;
    }
    return w > 0 ? w - gap : 0;
}

int sevenSegDraw(TFT_eSPI &tft, const char *s, int x, int y, int h,
                 uint16_t fg, uint16_t bg) {
    (void)bg;
    int cx = x;
    const int t = segT(h);
    const int gap = segGap(h);
    for (const char *p = s; *p; ++p) {
        drawDigit(tft, *p, cx, y, h, fg);
        if (*p == ' ' || *p == '.' || *p == ':') cx += t + gap;
        else                                    cx += segW(h) + gap;
    }
    return cx - x - gap;
}

// The tube '/': the digits' core-to-edge ramp taken from each pixel's distance to
// the stroke's centre line, with the outline blended into the background. The
// segments are axis-aligned and need no blending; a slanted stroke steps.
static void drawSlashTube(TFT_eSPI &tft, int x, int y, int h,
                          uint16_t core, uint16_t edge) {
    const int t = segT(h);
    const int w = segW(h);
    const int last = (t - 1) / 2;
    const float run  = w - w / 3 - t;
    const float topX = x + w / 6 + run + (t - 1) * 0.5f;   // centre line, top row
    const float step = run / (h - 1);
    const float norm = 1.0f / sqrtf(1.0f + step * step);
    for (int r = 0; r < h; r++) {
        const float mid = topX - r * step;
        for (int px = (int)mid - t; px <= (int)mid + t + 1; px++) {
            // Depth of the pixel centre inside the stroke (negative = outside).
            float d = t * 0.5f - fabsf(px - mid) * norm;
            float cover = constrain(d + 0.5f, 0.0f, 1.0f);
            if (cover <= 0.0f) continue;
            float k = last ? constrain((last + 0.5f - d) / last, 0.0f, 1.0f) : 0.0f;
            uint16_t c = tft.alphaBlend((uint8_t)(255.0f * (1.0f - k * k)), core, edge);
            tft.drawPixel(px, y + r, tft.alphaBlend((uint8_t)(255.0f * cover), c, COL_BG));
        }
    }
}

// ── Lit-tube variant ─────────────────────────────────────────────────────
// The digits drawn again and again, one pixel further in each time, from `edge`
// on the outline up to `core` along the middle of every segment. A whole layer
// is laid down before the next, so the corners join instead of cutting in.
int sevenSegDrawTube(TFT_eSPI &tft, const char *s, int x, int y, int h,
                     uint16_t core, uint16_t edge) {
    const int t = segT(h);
    const int gap = segGap(h);
    const int last = (t - 1) / 2;
    // A 3-4 px stroke is mostly outline: keep it brighter so small digits do
    // not go dim. (Below 3 px there is no outline at all, just the core.)
    if (last < 2) edge = tft.alphaBlend(128, core, edge);
    int cx = x;
    for (const char *p = s; *p; ++p) {
        if (*p == '/') drawSlashTube(tft, cx, y, h, core, edge);
        else for (int in = 0; in <= last; in++) {
            // Eased, so the fade sits in the outermost pixel and the stroke keeps
            // its weight: a linear ramp made the digits look thin and dim.
            int k = last - in;
            uint16_t c = k == 0 ? core
                       : tft.alphaBlend((uint8_t)(255 - k * k * 255 / (last * last)), core, edge);
            drawDigit(tft, *p, cx, y, h, c, in);
        }
        if (*p == ' ' || *p == '.' || *p == ':') cx += t + gap;
        else                                    cx += segW(h) + gap;
    }
    return cx - x - gap;
}

int sevenSegDegree(TFT_eSPI &tft, const char *s, int cx, int y, int h,
                   uint16_t fg, uint16_t ring) {
    const int UW = 7;
    int tw = sevenSegWidth(h, s);
    int x0 = cx - (tw + UW) / 2;
    sevenSegDrawTube(tft, s, x0, y, h, fg, colTubeEdge(fg));
    tft.drawCircle(x0 + tw + 4, y + 5, 2, ring);
    return tw + UW;
}

static void inkBounds(int h, const char *s, int *x0, int *x1) {
    const int t = segT(h);
    const int w = segW(h);
    const int gap = segGap(h);
    int cx = 0;
    int lo = 1 << 20, hi = -(1 << 20);
    for (const char *p = s; *p; ++p) {
        if (*p >= '0' && *p <= '9') {
            uint8_t m = SEG[*p - '0'];
            // Left edge: the left verticals or any horizontal bar reach x=0.
            int lx = (m & (SA | SG | SD | SF | SE)) ? 0 : (w - t);
            // Right edge: the right verticals or any horizontal bar reach w-1.
            int rx = (m & (SA | SG | SD | SB | SC)) ? (w - 1) : (w - 1);
            if (cx + lx < lo) lo = cx + lx;
            if (cx + rx > hi) hi = cx + rx;
            cx += w + gap;
        } else {
            cx += (*p == ' ' || *p == '.' || *p == ':') ? t + gap : w + gap;
        }
    }
    if (lo > hi) { lo = 0; hi = 0; }
    *x0 = lo;
    *x1 = hi;
}

int sevenSegInkX0(int h, const char *s) { int a, b; inkBounds(h, s, &a, &b); return a; }
int sevenSegInkX1(int h, const char *s) { int a, b; inkBounds(h, s, &a, &b); return b; }
