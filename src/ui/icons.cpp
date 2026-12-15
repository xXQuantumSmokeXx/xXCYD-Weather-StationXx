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
    // Union of three circles tangent to one base line. Top edge from the highest
    // circle at each column; bottom is the flat base between the side circles'
    // tangent points and the side circles' own lower arcs outside them — that is
    // what rounds the bottom corners instead of leaving vertical walls.
    const int by = cy + (r * 60) / 100;    // base line
    struct Dome { int dx, rad; };
    const Dome domes[3] = {
        { -(r * 50) / 100, (r * 46) / 100 },
        {  0,              (r * 60) / 100 },
        {  (r * 55) / 100, (r * 38) / 100 },
    };
    const int lx = cx + domes[0].dx - domes[0].rad;
    const int rx = cx + domes[2].dx + domes[2].rad;
    const int baseL = cx + domes[0].dx;    // left tangent point
    const int baseR = cx + domes[2].dx;    // right tangent point

    int prevTop = -1, prevBot = -1;
    for (int x = lx; x <= rx; x++) {
        int top = by;
        for (int i = 0; i < 3; i++) {
            int d = x - (cx + domes[i].dx);
            int rad = domes[i].rad;
            if (d >= -rad && d <= rad) {
                int t = (by - rad) - (int)(sqrtf((float)(rad * rad - d * d)) + 0.5f);
                if (t < top) top = t;
            }
        }
        int bot = by;
        const int edge = (x < baseL) ? 0 : (x > baseR) ? 2 : -1;
        if (edge >= 0) {
            int d = x - (cx + domes[edge].dx);
            int rad = domes[edge].rad;
            if (d >= -rad && d <= rad)
                bot = (by - rad) + (int)(sqrtf((float)(rad * rad - d * d)) + 0.5f);
        }
        if (bot < top) bot = top;
        if (fillCol) tft.drawFastVLine(x, top, bot - top + 1, fillCol);
        // Join column edges to the previous one: on steep parts a lone pixel per
        // column reads as a dotted rim (the black specks at the cloud ends).
        int t0 = (prevTop < 0) ? top : (prevTop < top ? prevTop : top);
        int t1 = (prevTop < 0) ? top : (prevTop > top ? prevTop : top);
        tft.drawFastVLine(x, t0, t1 - t0 + 1, col);
        // Bottom rim runs the whole width too, so the last few columns of each
        // corner arc are not bare fill hanging outside the base line.
        {
            int b0 = (prevBot < 0) ? bot : (prevBot < bot ? prevBot : bot);
            int b1 = (prevBot < 0) ? bot : (prevBot > bot ? prevBot : bot);
            tft.drawFastVLine(x, b0, b1 - b0 + 1, col);
        }
        prevTop = top;
        prevBot = bot;
    }
    tft.drawFastHLine(baseL, by, baseR - baseL + 1, col);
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
    int sr = (r * 70) / 100;
    drawSun(tft, cx + r / 3, cy - r / 3, sr, col);
    // Background-filled cloud so the sun's rays stop at its edge.
    drawCloudShape(tft, cx - r / 5, cy + r / 5, sr, col, COL_BG);
}

// ── Rain ─────────────────────────────────────────────────────────────────────
static void drawRain(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    // Cloud sits at cy like every other icon; precipitation hangs below it.
    drawCloud(tft, cx, cy, r, col);
    int dropY = cy + (r * 62) / 100;
    int len   = (r * 33) / 100;
    if (len < 3) len = 3;
    for (int i = -1; i <= 1; i++) {
        int x = cx + i * (r / 3);
        tft.drawLine(x, dropY, x - 1, dropY + len, COL_RAIN);
    }
}

// ── Drizzle ──────────────────────────────────────────────────────────────────
static void drawDrizzle(TFT_eSPI &tft, int cx, int cy, int r, uint16_t col) {
    drawCloud(tft, cx, cy, r, col);
    int dotY = cy + (r * 65) / 100;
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
    drawCloud(tft, cx, cy, r, col);
    int bx  = cx + r / 5;
    int by  = cy + (r * 62) / 100;
    int mid = by + (r * 20) / 100;
    int bot = by + (r * 38) / 100;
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
