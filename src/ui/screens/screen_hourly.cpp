#include "screen_hourly.h"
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
#include <cstring>
#include <math.h>

extern bool triggerWeatherRefresh();

#define WEATHER_STALE_SECS 1800UL  // 30 min — re-fetch when data older than this

// 6 cols × 2 rows = 12 hours
#define COLS   6
#define ROWS   2
#define COL_W  (SCREEN_W / COLS)          // 53px
#define ROW_H  ((CONTENT_H - 1) / ROWS)   // 96px
#define ICON_R 16

// Cell layout — hour / icon / temp / wind
#define OFF_HOUR  1    // FONT_MD 16px → ends 17
#define OFF_ICON  34   // icon center, r=16 (nudged down 2px)
#define OFF_TEMP  51   // FONT_LG 26px → ends 77
#define OFF_WIND  79   // FONT_MD 16px → ends 95

void screenHourlyDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "HOURLY", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 1, 15);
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

    for (int i = 0; i < HOURLY_COUNT; i++) {
        int col = i % COLS;
        int row = i / COLS;
        int x   = col * COL_W;
        int y   = CONTENT_Y + row * ROW_H;
        int cx  = x + COL_W / 2;

        tft.fillRect(x, y, COL_W, ROW_H, COL_BG);

        // ── Hour ──────────────────────────────────────────────────────────
        int h = g_hourly[i].hour % 12;
        if (h == 0) h = 12;
        const char *ap = (g_hourly[i].hour < 12) ? "a" : "p";
        char buf[12];
        snprintf(buf, sizeof(buf), "%d%s", h, ap);
        signCenter(tft, buf, cx, y + OFF_HOUR + 1, SIGN_MD, COL_WHITE, COL_BG);

        // ── Icon ──────────────────────────────────────────────────────────
        drawWmoIcon(tft, g_hourly[i].weather_code, cx, y + OFF_ICON, ICON_R, g_themeColor,
                    g_hourly[i].hour);

        // ── Temperature ───────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%d", (int)roundf(g_hourly[i].temp));
        {
            // Themed degree ring only (no F), digits + ring centred on the cell.
            // 28 px is the smallest height with a 3 px stroke; three characters
            // (102, -12) do not fit the cell at that size and drop to 22.
            int th = strlen(buf) > 2 ? 22 : 28;
            int ty = y + OFF_TEMP + 1 + (28 - th) / 2;
            int tw = sevenSegWidth(th, buf);
            int x0 = cx - (tw + 7) / 2;
            sevenSegDrawTube(tft, buf, x0, ty, th, COL_WHITE, colTubeEdge(COL_WHITE));
            tft.drawCircle(x0 + tw + 4, ty + 5, 2, g_themeColor);
        }

        // ── Wind ──────────────────────────────────────────────────────────
        snprintf(buf, sizeof(buf), "%dmph", (int)roundf(g_hourly[i].wind_speed));
        {
            // No glyph: with it "20mph" pushed the h across the 53 px cell.
            int ww = signWidth(tft, buf, SIGN_SM);
            signText(tft, buf, cx - ww / 2, y + OFF_WIND + 4, SIGN_SM, g_themeColor, COL_BG);
        }

        if (col < COLS - 1)
            tft.drawFastVLine(x + COL_W - 1, y, ROW_H, COL_THEME_DIM);
    }

    tft.drawFastHLine(0, CONTENT_Y + ROW_H, SCREEN_W, COL_THEME_DIM);
}

bool screenHourlyTap(int16_t x, int16_t y) { return false; }
