#include "icons.h"
#include "theme.h"
#include <math.h>

// Icons are drawn as 1 px line art, like the rest of the UI (map borders,
// corner brackets, rules). The earlier solid-fill shapes read as stickers next
// to the DIN typography; outlines sit in the same visual language.
//
// The cloud is the only non-trivial one: it is the union of three circles whose
// bottoms all sit on one base line, stroked by walking each column and plotting
// the top edge. That gives a clean silhouette without the internal arcs a naive
// three-circle stroke would leave.

// ── Cloud silhouette ─────────────────────────────────────────────────────────
// cy = centre of the centre dome, r = overall radius (the shape spans ~1.2r tall
// and 1.86r wide). fillCol is drawn inside the shape first: COL_BG to occlude
// whatever is behind it (partly-cloudy sun), 0 to leave it hollow.
static void drawCloudShape(TFT_eSPI &tft, int cx, int cy, int r,
                           uint16_t col, uint16_t fillCol) {
    // Union of three circles sitting on one base line, outlined by walking the
    // columns and taking the highest edge. The side circles are placed at the
    // centre circle's edge, so their lobes stick out instead of being buried —
    // that is what makes it read as a cloud and not a hill.
    const int by = cy + r / 2;             // base line
    struct Dome { int dx, rad; };
    const Dome domes[3] = {
        { -r * 55 / 100, r * 42 / 100 },
        {  0,            r * 50 / 100 },
        {  r * 55 / 100, r * 32 / 100 },
    };
    const int lx = cx + domes[0].dx - domes[0].rad;
    const int rx = cx + domes[2].dx + domes[2].rad;

    // Flat base with straight sides. Rounded bottom corners were tried twice
    // (dome-arc taper, then quarter-arcs) and both left 1 px stray pixels at this
    // size; a clean silhouette beats a wonky rounded one.
    int prevTop = -1;
    for (int x = lx; x <= rx; x++) {
        int top = by;
        for (int i = 0; i < 3; i++) {
            int d = x - (cx + domes[i].dx);
            int rad = domes[i].rad;
            if (d > -rad && d < rad) {
                int t = (by - rad) - (int)(sqrtf((float)(rad * rad - d * d)) + 0.5f);
                if (t < top) top = t;
            }
        }
        if (fillCol) tft.drawFastVLine(x, top, by - top, fillCol);
        // Join this column's edge to the previous one: on the steep part of the
        // curve the edge drops 2-3 px per column, and a lone pixel per column
        // reads as a dotted rim (the "black specks" at the ends of the cloud).
        int y0 = (prevTop < 0) ? top : (prevTop < top ? prevTop : top);
        int y1 = (prevTop < 0) ? top : (prevTop > top ? prevTop : top);
        tft.drawFastVLine(x, y0, y1 - y0 + 1, col);
        prevTop = top;
    }
    // Close the sides down to the base, then the base itself.
    tft.drawFastVLine(lx, by - domes[0].rad, domes[0].rad, col);
    tft.drawFastVLine(rx, by - domes[2].rad, domes[2].rad, col);
    tft.drawFastHLine(lx, by, rx - lx + 1, col);
}

static void drawCloud(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    // Half-bright interior with a full-brightness rim: at 16 px a pure line
    // drawing of this shape reads as a hat, and a fully solid body loses the
    // crisp edge that the rest of the UI has.
    drawCloudShape(tft, cx, cy, r, col, (uint16_t)(((col >> 1) & 0x7BEFu)));
}

// ── Sun ──────────────────────────────────────────────────────────────────────
static void drawSun(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    tft.drawCircle(cx, cy, r * 2 / 5, col);
    for (int i = 0; i < 8; i++) {
        float a = i * M_PI / 4.0f;
        int x0 = cx + (int)((r * 0.58f) * cosf(a));
        int y0 = cy + (int)((r * 0.58f) * sinf(a));
        int x1 = cx + (int)((r * 0.95f) * cosf(a));
        int y1 = cy + (int)((r * 0.95f) * sinf(a));
        tft.drawLine(x0, y0, x1, y1, col);
    }
}

// ── Partly Cloudy ────────────────────────────────────────────────────────────
static void drawPartlyCloudy(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    int sr = r * 3 / 5;
    drawSun(tft, cx + r / 3, cy - r / 3, sr, col);
    // Background-filled cloud so the sun's rays stop at its edge.
    drawCloudShape(tft, cx - r / 5, cy + r / 5, sr, col, COL_BG);
}

// ── Rain ─────────────────────────────────────────────────────────────────────
static void drawRain(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    drawCloud(tft, cx, cy - r / 3, r, col);
    int dropY = cy + r * 3 / 8;
    int len   = r / 2;
    for (int i = -1; i <= 1; i++) {
        int x = cx + i * (r / 3);
        tft.drawLine(x, dropY, x - 1, dropY + len, COL_RAIN);
    }
}

// ── Drizzle ──────────────────────────────────────────────────────────────────
static void drawDrizzle(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    drawCloud(tft, cx, cy - r / 3, r, col);
    int dotY = cy + r * 2 / 5;
    for (int i = -1; i <= 1; i++) {
        int x = cx + i * (r / 3);
        tft.drawPixel(x, dotY, COL_RAIN);
        tft.drawPixel(x, dotY + 2, COL_RAIN);
    }
}

// ── Snow ─────────────────────────────────────────────────────────────────────
static void drawSnow(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    for (int i = 0; i < 6; i++) {
        float a  = i * M_PI / 3.0f;
        float ca = cosf(a), sa = sinf(a);
        tft.drawLine(cx, cy, cx + (int)(r * ca), cy + (int)(r * sa), col);
        float bDist = 0.55f * r;
        int mx = cx + (int)(bDist * ca);
        int my = cy + (int)(bDist * sa);
        for (int s = -1; s <= 1; s += 2) {
            float ba = a + s * M_PI / 3.0f;
            tft.drawLine(mx, my,
                mx + (int)(r * 0.30f * cosf(ba)),
                my + (int)(r * 0.30f * sinf(ba)), col);
        }
    }
    tft.drawCircle(cx, cy, 1, col);
}

// ── Fog ──────────────────────────────────────────────────────────────────────
static void drawFog(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    static const float wf[] = { 0.65f, 1.0f, 0.85f, 0.70f, 0.50f };
    int spacing = r / 3;
    if (spacing < 3) spacing = 3;
    for (int i = 0; i < 5; i++) {
        int y  = cy + (i - 2) * spacing;
        int hw = (int)(r * wf[i]);
        tft.drawFastHLine(cx - hw, y, hw * 2, col);
    }
}

// ── Storm ────────────────────────────────────────────────────────────────────
static void drawStorm(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    drawCloud(tft, cx, cy - r / 3, r, col);
    int bx  = cx + r / 5;
    int by  = cy + r / 5;
    int mid = by + r * 2 / 5;
    int bot = by + r * 4 / 5;
    int lx  = bx - r / 3;
    for (int d = 0; d <= 1; d++) {
        tft.drawLine(bx + d, by,  lx + d, mid, COL_STORM);
        tft.drawLine(lx + d, mid, bx + d, mid, COL_STORM);
        tft.drawLine(bx + d, mid, lx + d, bot, COL_STORM);
    }
}

// ── Wind glyph ───────────────────────────────────────────────────────────────
// Three tapered strokes for the wind values in the hourly / 5-day columns.
void drawWindGlyph(TFT_eSPI &tft, int x, int cy, int w, uint16_t col) {
    tft.drawFastHLine(x, cy - 3, w,     col);
    tft.drawFastHLine(x, cy,     w - 2, col);
    tft.drawFastHLine(x, cy + 3, w - 4, col);
    // Little curl at the end of the top stroke, the usual "moving air" tell.
    tft.drawFastVLine(x + w, cy - 4, 2, col);
}

// ── Dispatch ─────────────────────────────────────────────────────────────────
void drawWeatherIcon(TFT_eSPI &tft, WxIcon icon, int cx, int cy, int r, uint16_t col) {
    switch (icon) {
        case WxIcon::Sun:          drawSun(tft, cx, cy, r, col);          break;
        case WxIcon::PartlyCloudy: drawPartlyCloudy(tft, cx, cy, r, col); break;
        case WxIcon::Cloudy:       drawCloud(tft, cx, cy, r, col);        break;
        case WxIcon::Fog:          drawFog(tft, cx, cy, r, col);          break;
        case WxIcon::Drizzle:      drawDrizzle(tft, cx, cy, r, col);      break;
        case WxIcon::Rain:         drawRain(tft, cx, cy, r, col);         break;
        case WxIcon::Snow:         drawSnow(tft, cx, cy, r, col);         break;
        case WxIcon::Showers:      drawRain(tft, cx, cy, r, col);         break;
        case WxIcon::Storm:        drawStorm(tft, cx, cy, r, col);        break;
    }
}
