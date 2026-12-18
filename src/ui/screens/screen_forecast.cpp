#include "screen_forecast.h"
#include "../theme.h"
#include "../widgets.h"
#include "../icons.h"
#include "../signfont.h"
#include "../sevenseg.h"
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
#define OFF_ICON  44   // icon center, r=20 (moved up 10px total)
#define OFF_HI    92   // FONT_LG 26px → ends 118 (down 2px)
#define OFF_LO    122  // FONT_LG 26px → ends 148 (down 2px)
#define OFF_COND  66   // just under the weather icon (moved up 5px)
#define OFF_WIND  159  // centred in the space between LO and the bottom bar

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
        signCenter(tft, label, cx, CONTENT_Y + OFF_DAY + 1, SIGN_MD, COL_WHITE, bg);

        // ── Icon ──────────────────────────────────────────────────────────
        drawWmoIcon(tft, g_daily[i].weather_code, cx, CONTENT_Y + OFF_ICON, ICON_R,
                    g_themeColor, 12);

        char buf[12];

        // ── High temp ─────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%d", (int)roundf(g_daily[i].temp_max));
        sevenSegDegree(tft, buf, cx, CONTENT_Y + OFF_HI - 3, 26, COL_WHITE, g_themeColor, bg);

        // ── Low temp ──────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%d", (int)roundf(g_daily[i].temp_min));
        sevenSegDegree(tft, buf, cx, CONTENT_Y + OFF_LO, 26, COL_WHITE, g_themeColor, bg);

        // ── Wind ──────────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%dmph", (int)roundf(g_daily[i].wind_speed));
        {
            int ww = signWidth(tft, buf, SIGN_SM);
            signText(tft, buf, cx - ww / 2, CONTENT_Y + OFF_WIND + 6, SIGN_SM,
                     g_themeColor, bg);
        }

        // ── Condition ─────────────────────────────────────────────────────
        const char *cond = wmoDescription(g_daily[i].weather_code);
        int cw = signWidth(tft, cond, SIGN_XS);
        if (cw <= DAY_W) {
            signCenter(tft, cond, cx, CONTENT_Y + OFF_COND + 1, SIGN_XS, g_themeColor, bg);
        }
    }
}
