#include "screen_forecast.h"
#include "../theme.h"
#include "../widgets.h"
#include "../icons.h"
#include "../../config/config.h"
#include "../../modules/weather.h"
#include "../../modules/location.h"
#include "../../modules/time_sync.h"
#include <cstdio>
#include <math.h>

extern bool triggerWeatherRefresh();

#define WEATHER_STALE_SECS 1800UL  // 30 min — re-fetch when data older than this

#define DAY_W   (SCREEN_W / DAILY_COUNT)   // 64px per day
#define ICON_R  20

// Column layout; CONTENT_H = 194px
#define OFF_DAY   2    // FONT_MD 16px → ends 18
#define OFF_ICON  54   // icon center, r=20
#define OFF_HI    90   // FONT_LG 26px → ends 116
#define OFF_LO    120  // FONT_LG 26px → ends 146
#define OFF_WIND  152  // FONT_MD 16px → ends 168
#define OFF_COND  174  // FONT_SM 8px  → ends 182

void screenForecastDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "5-DAY", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 2, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    if (!g_current.valid) {
        bodyTextCenter(tft, "No weather data", SCREEN_W / 2, 110, g_themeColor);
        return;
    }

    // Trigger a background weather refresh if data is stale
    if (wifiOk && g_weatherUpdatedEpoch > 0 &&
        time(nullptr) - (time_t)g_weatherUpdatedEpoch > WEATHER_STALE_SECS) {
        triggerWeatherRefresh();
    }

    for (int i = 0; i < DAILY_COUNT; i++) {
        int x  = i * DAY_W;
        int cx = x + DAY_W / 2;
        uint16_t bg = (i % 2 == 0) ? COL_BG : COL_ALTROW;
        tft.fillRect(x, CONTENT_Y, DAY_W, CONTENT_H, bg);

        if (i < DAILY_COUNT - 1)
            tft.drawFastVLine(x + DAY_W - 1, CONTENT_Y, CONTENT_H, COL_THEME_DIM);

        // ── Day label ─────────────────────────────────────────────────────
        const char *label = (i == 0) ? "NOW" : g_daily[i].day;
        bodyTextCenter(tft, label, cx, CONTENT_Y + OFF_DAY, COL_WHITE, bg);

        // ── Icon ──────────────────────────────────────────────────────────
        drawWmoIcon(tft, g_daily[i].weather_code, cx, CONTENT_Y + OFF_ICON, ICON_R, g_themeColor);

        char buf[12];

        // ── High temp ─────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%d", (int)roundf(g_daily[i].temp_max));
        drawMidNumUnit(tft, buf, true, cx, CONTENT_Y + OFF_HI, COL_WHITE, bg);

        // ── Low temp ──────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%d", (int)roundf(g_daily[i].temp_min));
        drawMidNumUnit(tft, buf, true, cx, CONTENT_Y + OFF_LO, COL_WHITE, bg);

        // ── Wind ──────────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%dmph", (int)roundf(g_daily[i].wind_speed));
        {
            const int gw = 9, ggap = 4;
            int ww = bodyWidth(tft, buf);
            int wx = cx - (gw + ggap + ww) / 2;
            drawWindGlyph(tft, wx, CONTENT_Y + OFF_WIND + 8, gw, g_themeColor);
            bodyText(tft, buf, wx + gw + ggap, CONTENT_Y + OFF_WIND, COL_WIND, bg);
        }

        // ── Condition ─────────────────────────────────────────────────────
        const char *cond = wmoDescription(g_daily[i].weather_code);
        int cw = smallWidth(tft, cond);
        if (cw <= DAY_W) {
            smallTextCenter(tft, cond, cx, CONTENT_Y + OFF_COND, g_themeColor, bg);
        }
    }
}
