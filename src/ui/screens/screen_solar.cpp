#include "screen_solar.h"
#include "../theme.h"
#include "../widgets.h"
#include "../signfont.h"
#include "../sevenseg.h"
#include "../../config/config.h"
#include "../../modules/location.h"
#include "../../modules/time_sync.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <StreamString.h>
#include <ArduinoJson.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <time.h>

#define SOLAR_CACHE_MS (15UL * 60UL * 1000UL)
// Minimum gap between attempts while the data is stale.  Without this, a failed
// fetch leaves stale() true and every redraw (including the one the completion
// handler requests) fires another request â€” a hot loop.
#define SOLAR_RETRY_MS (60UL * 1000UL)

struct SolarState {
    bool valid = false;
    bool fetchedOnce = false;
    unsigned long fetchedMs = 0;
    float kp = 0;
    float kpHist[8] = {0};
    int histCount = 0;
    float windKms = 0;
    float density = 0;
    float bz = 0;
    float bt = 0;
    float solarTemp = 0;
    float xrayFlux = 0;
    float cmeSpeedKms = 0;
    char xrayClass[8] = "N/A";
    char flareClass[8] = "NONE";
    char flareTime[14] = "---";
    char cmeTime[14] = "NONE";
    char sync[16] = "--:--";
};

static SolarState s_solar;
static bool s_forceRefresh = false;
static unsigned long s_lastAttemptMs = 0;   // last fetch attempt, success or not
bool g_solarPending = false;

static const char *kpCondition(float kp) {
    if (kp < 3) return "QUIET";
    if (kp < 4) return "UNSETTLED";
    if (kp < 5) return "ACTIVE";
    if (kp < 6) return "G1 MINOR";
    if (kp < 7) return "G2 MODERATE";
    if (kp < 8) return "G3 STRONG";
    if (kp < 9) return "G4 SEVERE";
    return "G5 EXTREME";
}

static uint16_t kpColor(float kp) {
    if (kp >= 5) return COL_RED;
    if (kp >= 3) return COL_AMBER;
    return g_themeColor;
}

static const char *auroraLabel(float kp) {
    if (kp < 5) return "NONE";
    if (kp < 7) return "HIGH LAT";
    if (kp < 8) return "POSSIBLE";
    return "LIKELY";
}

// "MM-DD HH:MM" rather than just HH:MM: if the screen went a day without a
// successful fetch, the time alone would look current against a 9:31 clock.
static void stampSync() {
    time_t now = time(nullptr);
    if (now < 1700000000L) {
        snprintf(s_solar.sync, sizeof(s_solar.sync), "--:--");
        return;
    }
    struct tm tm;
    localtime_r(&now, &tm);
    snprintf(s_solar.sync, sizeof(s_solar.sync), "%02d-%02d %02d:%02d",
             tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
}

static bool stale() {
    if (!s_solar.fetchedOnce) return true;
    if (s_forceRefresh) return true;
    return millis() - s_solar.fetchedMs > SOLAR_CACHE_MS;
}

static void copyFit(const char *src, char *dst, size_t len) {
    if (!src || len == 0) return;
    strncpy(dst, src, len - 1);
    dst[len - 1] = 0;
}

void solarFetch(bool wifiOk) {
    if (!wifiOk || !WiFi.isConnected()) {
        return;
    }
    s_lastAttemptMs = millis();

    // One request to the Worker replaces five SWPC calls (two of them Range
    // reads against multi-megabyte files) plus the DONKI CME lookup.
    WiFiClient client;
    HTTPClient http;
    http.begin(client, "http://quantum-meteor.qsmoke.workers.dev/solar");
    http.setTimeout(15000);
    int code = http.GET();
    if (code != 200) {
        http.end();
        Serial.printf("[SOLAR] http %d\n", code);
        return;
    }

    StreamString ss;
    http.writeToStream(&ss);
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, ss.c_str())) {
        Serial.println("[SOLAR] json parse failed");
        return;
    }

    // Kp = 0 is a real reading (geomagnetically quiet), not a missing payload.
    // The old `kp <= 0` guard treated a quiet sun as a failed fetch and never
    // updated the cache timer, so stale() stayed true and every redraw fired
    // another request.  Sentinel -1 tells "no kp field" apart from "kp is 0".
    float kp = doc["kp"] | -1.0f;
    if (kp < 0.0f) {
        Serial.println("[SOLAR] payload has no kp");
        return;                                // retry after SOLAR_RETRY_MS
    }

    s_solar.kp       = kp;
    s_solar.windKms  = doc["wind"] | 0.0f;
    s_solar.density  = doc["dens"] | 0.0f;
    s_solar.solarTemp= doc["temp"] | 0.0f;
    s_solar.bz       = doc["bz"]   | 0.0f;
    s_solar.bt       = doc["bt"]   | 0.0f;
    s_solar.xrayFlux = doc["xray"] | 0.0f;
    s_solar.cmeSpeedKms = doc["cme"] | 0.0f;

    copyFit(doc["xclass"]    | "N/A", s_solar.xrayClass, sizeof(s_solar.xrayClass));
    copyFit(doc["flare"]     | "NONE", s_solar.flareClass, sizeof(s_solar.flareClass));
    copyFit(doc["flareTime"] | "---", s_solar.flareTime, sizeof(s_solar.flareTime));
    copyFit(doc["cmeTime"]   | "NONE", s_solar.cmeTime, sizeof(s_solar.cmeTime));

    int n = 0;
    for (JsonVariant v : doc["hist"].as<JsonArray>()) {
        if (n >= 8) break;
        s_solar.kpHist[n++] = v | 0.0f;
    }
    s_solar.histCount = n;
    for (int i = n; i < 8; ++i) s_solar.kpHist[i] = s_solar.kp;

    s_solar.valid = true;
    s_solar.fetchedMs = millis();
    s_solar.fetchedOnce = true;
    stampSync();
    Serial.printf("[SOLAR] kp=%.2f xclass=%s wind=%.0f\n",
                  s_solar.kp, s_solar.xrayClass, s_solar.windKms);
}

static void drawSolarContent(TFT_eSPI &tft) {
    uint16_t kc = kpColor(s_solar.kp);
    char buf[32];

    // The Kp column is x 0..112: centre the title, value and condition in it.
    signCenter(tft, "Kp INDEX", 56, CONTENT_Y + 4, SIGN_SM, g_themeColor, COL_BG);

    snprintf(buf, sizeof(buf), "%.1f", s_solar.kp);
    {
        // Centre the lit segments, not the digit boxes: a leading "1" only
        // lights its right-hand strokes, which pushed "1.0" 10 px off.
        int kx = 56 - (sevenSegInkX0(47, buf) + sevenSegInkX1(47, buf)) / 2;
        // Centred between the ink of the title (ends y=35) and the condition
        // (starts y=107 at 15 px).
        // White when calm; amber / red still flag an elevated or storm reading.
        uint16_t dc = s_solar.kp >= 3 ? kc : COL_WHITE;
        sevenSegDrawTube(tft, buf, kx, 48, 47, dc, colTubeEdge(dc));
    }

    // The condition can be long ("G2 MODERATE" is 133 px at 15 px) and would
    // cross the divider at x=112; step down a size until it fits the column.
    {
        const char *cond = kpCondition(s_solar.kp);
        int sz = SIGN_MD;
        if (signWidth(tft, cond, sz) > 100) sz = SIGN_BAR;
        if (signWidth(tft, cond, sz) > 100) sz = SIGN_SM;
        // Baseline pinned to y=118 at every size: 7 px clear of the chart rule
        // at 125, the same gap the title has under the top bar.
        int asc = sz == SIGN_MD ? 13 : sz == SIGN_BAR ? 11 : 9;
        signCenter(tft, cond, 56, 118 - asc, sz, kc, COL_BG);
    }

    tft.drawFastVLine(112, CONTENT_Y + 4, 88, g_themeColor);

    struct Stat { const char *label; char value[18]; uint16_t color; } stats[6];
    snprintf(stats[0].value, sizeof(stats[0].value), "%.0f km/s", s_solar.windKms);
    stats[0].label = "WIND"; stats[0].color = COL_WHITE;
    snprintf(stats[1].value, sizeof(stats[1].value), "%.1f nT", s_solar.bz);
    stats[1].label = "Bz"; stats[1].color = COL_WHITE;
    snprintf(stats[2].value, sizeof(stats[2].value), "%.1f p/cc", s_solar.density);
    stats[2].label = "DENS"; stats[2].color = COL_WHITE;
    snprintf(stats[3].value, sizeof(stats[3].value), "%s", s_solar.xrayClass);
    stats[3].label = "XRAY"; stats[3].color = COL_AMBER;
    snprintf(stats[4].value, sizeof(stats[4].value), "%s", s_solar.flareClass);
    stats[4].label = "FLR"; stats[4].color = COL_AMBER;
    if (s_solar.cmeSpeedKms > 0) snprintf(stats[5].value, sizeof(stats[5].value), "%.0f", s_solar.cmeSpeedKms);
    else snprintf(stats[5].value, sizeof(stats[5].value), "%s", s_solar.cmeTime);
    stats[5].label = "CME kms"; stats[5].color = (s_solar.cmeSpeedKms > 0 || strcmp(s_solar.cmeTime, "NONE") != 0) ? COL_RED : COL_WHITE;

    for (int i = 0; i < 6; ++i) {
        int col = i / 3;
        int row = i % 3;
        int x = col == 0 ? 124 : 196;
        // 30 px rows starting 10 px down: the block then ends level with the
        // bottom of the divider instead of leaving a gap above the chart rule.
        int y = CONTENT_Y + 10 + row * 30;
        signText(tft, stats[i].label, x, y - 2, SIGN_SM, g_themeColor, COL_BG);
        // Values at 10 px: the three columns are 72/56/68 px wide and Orbitron
        // at 15 px overflows them ("422 km/s" is 86 px).
        signText(tft, stats[i].value, x, y + 9, SIGN_SM, stats[i].color, COL_BG);
    }

    // 3rd column â€” BT, TEMP, AURORA (labels FONT_SM, values FONT_MD)
    int ax = 255, ay = CONTENT_Y + 10;

    // BT â€” row 0
    char btBuf[12];
    snprintf(btBuf, sizeof(btBuf), "%.1f nT", s_solar.bt);
    signText(tft, "BT", ax, ay - 2, SIGN_SM, g_themeColor, COL_BG);
    signText(tft, btBuf, ax, ay + 9, SIGN_SM, COL_WHITE, COL_BG);

    // TEMP â€” row 1
    char tempBuf[12];
    if (s_solar.solarTemp >= 1000000)
        snprintf(tempBuf, sizeof(tempBuf), "%.1fM K", s_solar.solarTemp / 1000000.0f);
    else if (s_solar.solarTemp >= 1000)
        snprintf(tempBuf, sizeof(tempBuf), "%.0fK K", s_solar.solarTemp / 1000.0f);
    else if (s_solar.solarTemp > 0)
        snprintf(tempBuf, sizeof(tempBuf), "%.0f K", s_solar.solarTemp);
    else
        snprintf(tempBuf, sizeof(tempBuf), "N/A");
    signText(tft, "TEMP", ax, ay + 28, SIGN_SM, g_themeColor, COL_BG);
    signText(tft, tempBuf, ax, ay + 39, SIGN_SM, COL_WHITE, COL_BG);

    // AURORA â€” row 2 (bottom)
    const char *al = auroraLabel(s_solar.kp);
    uint16_t ac = COL_WHITE;
    if (s_solar.kp < 5)       ac = COL_WHITE;
    else if (s_solar.kp < 7)  ac = COL_AMBER;
    else if (s_solar.kp < 8)  ac = COL_WHITE;
    else                      ac = COL_RED;
    signText(tft, "AURORA", ax, ay + 58, SIGN_SM, g_themeColor, COL_BG);
    signText(tft, al, ax, ay + 69, SIGN_SM, ac, COL_BG);

    int chartY = CONTENT_Y + 104;
    tft.drawFastHLine(0, chartY - 2, SCREEN_W, g_themeColor);
    {
        int hx = 8 + signText(tft, "24H ", 8, chartY + 1, SIGN_SM, COL_WHITE, COL_BG);
        signText(tft, "Kp HISTORY", hx, chartY + 1, SIGN_SM, g_themeColor, COL_BG);
    }

    // Last successful fetch, right-aligned on the same row â€” the only free
    // strip on this page (the bars start at chartY + 17).  Same colour as the
    // label: COL_DIM was too faint to spot on the panel.
    char stamp[24];
    snprintf(stamp, sizeof(stamp), "SYNC %s", s_solar.sync);
    {
        int sx = SCREEN_W - 8 - signWidth(tft, stamp, SIGN_SM);
        int lw = signWidth(tft, "SYNC ", SIGN_SM);
        signText(tft, "SYNC ", sx, chartY + 1, SIGN_SM, g_themeColor, COL_BG);
        signText(tft, s_solar.sync, sx + lw, chartY + 1, SIGN_SM, COL_WHITE, COL_BG);
    }

    const int barW = 30;
    const int gap = 8;
    const int maxH = 56;
    const int startX = (SCREEN_W - (8 * barW + 7 * gap)) / 2;
    const int baseY = chartY + 73;
    const int spanW = 8 * barW + 7 * gap;

    // Baseline rule grounds the series â€” without it the bars float in the black.
    tft.drawFastHLine(startX, baseY, spanW, COL_THEME_DIM);

    // Peak of the window, so the shape can be read without counting bars.
    int peakIdx = 0;
    for (int i = 1; i < 8; ++i)
        if (s_solar.kpHist[i] > s_solar.kpHist[peakIdx]) peakIdx = i;

    for (int i = 0; i < 8; ++i) {
        float kp = s_solar.kpHist[i];
        int h = (int)(kp / 9.0f * maxH);
        if (h < 2) h = 2;
        int x = startX + i * (barW + gap);
        uint16_t c = kpColor(kp);
        tft.drawRect(x, baseY - maxH, barW, maxH, COL_THEME_DIM);

        // Vertical gradient, bright at the top of the column and fading toward
        // the baseline: reads as a lit column rather than a flat block.
        if (h > 2) {
            tft.fillRectVGradient(x + 1, baseY - h, barW - 2, h,
                                  c, colFade(c));
        } else {
            tft.fillRect(x + 1, baseY - h, barW - 2, h, c);
        }

        snprintf(buf, sizeof(buf), "%.0f", kp);
        signCenter(tft, buf, x + barW / 2, baseY + 2, SIGN_SM,
                   (i == peakIdx && kp >= 1.0f) ? COL_AMBER : c, COL_BG);

        // Amber cap on the peak column.
        if (i == peakIdx && kp >= 1.0f)
            tft.drawFastHLine(x, baseY - h - 2, barW, COL_AMBER);
    }
}

void screenSolarDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "SOLAR", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 3, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    // Fetch when there is no data, the cache has aged out, or the user tapped
    // the top bar.  A stale cache plus a failed fetch must not retry on every
    // redraw, so attempts are at least SOLAR_RETRY_MS apart; a manual refresh
    // skips the cooldown.
    bool force = s_forceRefresh;
    bool due   = force || !s_solar.fetchedOnce || stale();
    bool cooled = force || s_lastAttemptMs == 0 ||
                  (millis() - s_lastAttemptMs > SOLAR_RETRY_MS);
    bool doFetch = due && cooled && wifiOk && !g_solarPending;
    s_forceRefresh = false;

    if (doFetch) {
        triggerSolarFetch();
    }

    if (s_solar.valid) {
        drawSolarContent(tft);
    } else if (g_solarPending) {
        signCenter(tft, "Fetching solar...", SCREEN_W / 2, 108, SIGN_MD, g_themeColor, COL_BG);
    } else {
        signCenter(tft, wifiOk ? "No solar data" : "Solar offline",
                   SCREEN_W / 2, 100, SIGN_MD, g_themeColor, COL_BG);
        signCenter(tft, "Connect WiFi and revisit this screen",
                   SCREEN_W / 2, 124, SIGN_SM, g_themeColor, COL_BG);
    }
}

void screenSolarTap(TFT_eSPI &tft, int16_t x, int16_t y, bool wifiOk) {
    if (y <= TOPBAR_H && wifiOk) {
        s_forceRefresh = true;
        s_solar.fetchedMs = 0;
        s_lastAttemptMs = 0;
    }
}
