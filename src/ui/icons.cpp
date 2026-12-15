#include "icons.h"
#include "theme.h"
#include "meteo_icons.h"
#include <time.h>
#include <string.h>

// Weather icons are the Meteocons set (Bas Milius, MIT): hand-drawn filled
// shapes rasterised to 48 / 40 / 32 px RGB565 + alpha (src/ui/meteo_icons.cpp).
// They bring colour to the icon column, so they are drawn over the panel's
// background colour with per-pixel alpha blending in normal mode, and as a
// monochrome silhouette in "Light" (inverted) mode where the background is
// white and pale cloud fills would disappear.

static inline uint16_t blend565(uint16_t fg, uint16_t bg, uint8_t a) {
    if (a == 0) return bg;
    if (a == 255) return fg;
    uint32_t r = ((fg >> 11) & 0x1F) * a + ((bg >> 11) & 0x1F) * (255 - a);
    uint32_t g = ((fg >>  5) & 0x3F) * a + ((bg >>  5) & 0x3F) * (255 - a);
    uint32_t b = (fg        & 0x1F) * a + (bg        & 0x1F) * (255 - a);
    return (uint16_t)(((r / 255) << 11) | ((g / 255) << 5) | (b / 255));
}

// "7:23a" / "4:36p" -> hour 0..23, -1 on a placeholder.
static int sunHour(const char *s) {
    if (!s || !s[0] || s[0] == '-') return -1;
    int h = 0;
    const char *p = s;
    while (*p >= '0' && *p <= '9') { h = h * 10 + (*p - '0'); p++; }
    if (h > 23) return -1;
    const char *q = strchr(s, 'a');
    if (!q) q = strchr(s, 'p');
    if (!q) return -1;
    if (*q == 'p' && h < 12) h += 12;
    if (*q == 'a' && h == 12) h = 0;
    return h;
}

static bool hourIsNight(int hour) {
    if (hour < 0 || hour > 23) return false;
    int sr = sunHour(g_daily[0].sunrise);
    int ss = sunHour(g_daily[0].sunset);
    if (sr < 0 || ss < 0) return false;
    return hour < sr || hour >= ss;
}

static int currentLocalHour() {
    time_t now = time(nullptr);
    if (now < 1700000000L) return 12;          // clock not set: assume day
    struct tm tm;
    localtime_r(&now, &tm);
    return tm.tm_hour;
}

static MeteoIcon pickIcon(WxIcon icon, bool night) {
    switch (icon) {
        case WxIcon::Sun:          return night ? M_CLEAR_NIGHT : M_CLEAR_DAY;
        case WxIcon::PartlyCloudy: return night ? M_PARTLY_CLOUDY_NIGHT : M_PARTLY_CLOUDY_DAY;
        case WxIcon::Cloudy:       return M_CLOUDY;
        case WxIcon::Fog:          return M_FOG;
        case WxIcon::Drizzle:      return M_DRIZZLE;
        case WxIcon::Rain:         return M_RAIN;
        case WxIcon::Snow:         return M_SNOW;
        case WxIcon::Showers:      return night ? M_PARTLY_CLOUDY_NIGHT_RAIN
                                                : M_PARTLY_CLOUDY_DAY_RAIN;
        case WxIcon::Storm:        return M_THUNDERSTORMS;
    }
    return M_CLOUDY;
}

void drawWeatherIcon(TFT_eSPI &tft, WxIcon icon, int cx, int cy, int r,
                     uint16_t col, int hour) {
    const int size = r * 2;
    const int si = (size >= 46) ? M_SIZE_48 : (size >= 38) ? M_SIZE_40 : M_SIZE_32;
    const MeteoImg &im = g_meteoIcons[pickIcon(icon, hourIsNight(hour < 0 ? currentLocalHour() : hour))][si];
    const uint16_t bg = COL_BG;
    const int x0 = cx - im.w / 2;
    const int y0 = cy - im.w / 2;

    for (int y = 0; y < im.w; y++) {
        const uint16_t *prow = im.px + y * im.w;
        const uint8_t *arow = im.a + y * im.w;
        for (int x = 0; x < im.w; x++) {
            uint8_t a = arow[x];
            if (a == 0) continue;
            // Themed: the icon is drawn in the active theme colour, the
            // Meteocons colours are not used (the Light mode falls back to the
            // same silhouette automatically).
            (void)prow;
            uint16_t c = col;
            tft.drawPixel(x0 + x, y0 + y, blend565(c, bg, a));
        }
    }
}

// Three tapered strokes for the wind values (kept for the hourly / 5-day
// columns, currently unused after those were simplified).
void drawWindGlyph(TFT_eSPI &tft, int x, int cy, int w, uint16_t col) {
    tft.drawFastHLine(x, cy - 3, w,     col);
    tft.drawFastHLine(x, cy,     w - 2, col);
    tft.drawFastHLine(x, cy + 3, w - 4, col);
    tft.drawFastVLine(x + w, cy - 4, 2, col);
}
