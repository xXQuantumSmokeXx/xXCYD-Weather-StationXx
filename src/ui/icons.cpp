#include "icons.h"
#include "theme.h"
#include "meteo_icons.h"
#include <time.h>
#include <string.h>

// Weather icons are the Meteocons set (Bas Milius, MIT): hand-drawn filled
// shapes rasterised to 48 / 40 / 32 px RGB565 + alpha (src/ui/meteo_icons.cpp).
// They are drawn as a flat monochrome silhouette in the active theme colour.
//
// The alpha plane is a coverage mask with a soft (LANCZOS) edge.  Blending that
// edge produced a dark rim around the cloud: the 1-USB panel hid it, but the
// 2-USB panel showed it as a black outline, and gamma-correcting the blend only
// moved the outline closer to the edge.  Most of the faint edge is ringing from
// the downscale (alpha 1..5 alone is more than a third of the partial pixels),
// so no blend is used: pixels below the coverage cut are dropped and the rest
// are drawn at full theme colour.  No dim rim pixel is ever drawn.
#define ICON_COVERAGE_CUT 96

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
    const int x0 = cx - im.w / 2;
    const int y0 = cy - im.w / 2;

    for (int y = 0; y < im.w; y++) {
        const uint16_t *prow = im.px + y * im.w;
        const uint8_t *arow = im.a + y * im.w;
        for (int x = 0; x < im.w; x++) {
            if (arow[x] < ICON_COVERAGE_CUT) continue;
            // Themed flat silhouette: the Meteocons RGB plane is not used, and
            // the Light (inverted) mode gets the same silhouette in its colour.
            (void)prow;
            tft.drawPixel(x0 + x, y0 + y, col);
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
