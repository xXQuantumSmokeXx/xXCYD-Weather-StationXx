#include "screen_current.h"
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
#include <time.h>

extern bool triggerWeatherRefresh();

#define WEATHER_STALE_SECS 1800UL  // 30 min — re-fetch when data older than this

static float calcDewPoint(float tempF, int humidity) {
    if (humidity <= 0) return tempF;
    return tempF - ((100.0f - (float)humidity) / 5.0f);
}

static float calcHeatIndex(float T, int RH) {
    if (T < 80.0f || RH < 40) return T;
    float T2 = T * T;
    float RH2 = (float)(RH * RH);
    float hi = -42.379f + 2.04901523f * T + 10.14333127f * (float)RH
             - 0.22475541f * T * (float)RH
             - 6.83783e-3f * T2 - 5.481717e-2f * RH2
             + 1.22874e-3f * T2 * (float)RH
             + 8.5282e-4f * T * RH2
             - 1.99e-6f * T2 * RH2;
    if ((float)RH < 13.0f && T > 80.0f && T < 112.0f)
        hi -= ((13.0f - (float)RH) / 4.0f) * sqrtf((17.0f - fabsf(T - 95.0f)) / 17.0f);
    if ((float)RH > 85.0f && T > 80.0f && T < 87.0f)
        hi += (((float)RH - 85.0f) / 10.0f) * ((87.0f - T) / 5.0f);
    return hi;
}

static float calcWindChill(float T, float windMph) {
    if (T > 50.0f || windMph < 3.0f) return T;
    float powV = powf(windMph, 0.16f);
    return 35.74f + 0.6215f * T - 35.75f * powV + 0.4275f * T * powV;
}

static void getFeelsLike(float tempF, int humidity, float windMph,
                         const char **label, float *value) {
    if (tempF > 80.0f && humidity >= 40) {
        *label = "heat index";
        *value = calcHeatIndex(tempF, humidity);
    } else if (tempF < 50.0f && windMph >= 3.0f) {
        *label = "Wind Chill";
        *value = calcWindChill(tempF, windMph);
    } else {
        *label = "feels like";
        *value = tempF;
    }
}

// Lunar phase: 0.0 = new, 0.5 = full, 1.0 = new
static float getMoonPhase() {
    time_t now = time(nullptr);
    const time_t knownNewMoon = 947182440;   // Jan 6 2000 18:14 UTC
    const double lunarCycle   = 29.53058867 * 86400.0;
    double phase = fmod(difftime(now, knownNewMoon), lunarCycle) / lunarCycle;
    if (phase < 0.0) phase += 1.0;
    return (float)phase;
}

static const char* moonPhaseName(float phase) {
    if (phase < 0.04f || phase > 0.96f) return "NEW MOON";
    if (phase < 0.23f) return "WAX CRSC";
    if (phase < 0.27f) return "1ST QTR";
    if (phase < 0.48f) return "WAX GIBB";
    if (phase < 0.52f) return "FULL MOON";
    if (phase < 0.73f) return "WAN GIBB";
    if (phase < 0.77f) return "3RD QTR";
    return "WAN CRSC";
}

static inline uint16_t moonBlend(uint16_t fg, uint16_t bg, uint8_t a) {
    uint32_t r = ((fg >> 11) & 0x1F) * a + ((bg >> 11) & 0x1F) * (255 - a);
    uint32_t g = ((fg >>  5) & 0x3F) * a + ((bg >>  5) & 0x3F) * (255 - a);
    uint32_t b = (fg        & 0x1F) * a + (bg        & 0x1F) * (255 - a);
    return (uint16_t)(((r / 255) << 11) | ((g / 255) << 5) | (b / 255));
}

static void drawMoonPhase(TFT_eSPI &tft, int cx, int cy, int r, float phase) {
    // 3x3 supersampled disc: the lit area runs right out to the limb, and the
    // dim rim is only drawn on the dark side. Both come from the same pass - a
    // separate outline circle on top left a ragged black gap inside the rim.
    const float r2  = (r + 0.5f) * (r + 0.5f);
    const float ri2 = (r - 0.7f) * (r - 0.7f);
    // Terminator: the edge of the lit half seen at the phase angle, so the lit
    // area matches the illumination % printed under the disc.
    const float term = cosf(phase * 2.0f * 3.14159265f);
    for (int dy = -r - 1; dy <= r + 1; dy++) {
        for (int dx = -r - 1; dx <= r + 1; dx++) {
            int lit = 0, rim = 0;
            for (int sy = 0; sy < 3; sy++) {
                for (int sx = 0; sx < 3; sx++) {
                    float fx = dx + (sx + 0.5f) / 3.0f - 0.5f;
                    float fy = dy + (sy + 0.5f) / 3.0f - 0.5f;
                    float d2 = fx * fx + fy * fy;
                    if (d2 > r2) continue;
                    float hw = sqrtf(r2 - fy * fy);
                    bool isLit = (phase <= 0.5f) ? (fx >= hw * term)
                                                 : (fx <= -hw * term);
                    if (isLit)          lit++;
                    else if (d2 >= ri2) rim++;
                }
            }
            if (lit + rim == 0) continue;
            uint16_t c = moonBlend(COL_THEME_DIM, COL_BG, (uint8_t)(rim * 255 / 9));
            if (lit > 0) c = moonBlend(g_themeColor, c, (uint8_t)(lit * 255 / 9));
            tft.drawPixel(cx + dx, cy + dy, c);
        }
    }
}

void screenCurrentDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "NOW", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 0, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    if (!g_current.valid) {
        char ebuf[48];
        bodyText(tft, "No weather data", 20, 100, g_themeColor);
        snprintf(ebuf, sizeof(ebuf), "Err:%d Loc:%d Wifi:%d", g_weatherError, (int)g_location.valid, (int)wifiOk);
        bodyText(tft, ebuf, 20, 120, g_themeColor);
        return;
    }

    // Trigger a background weather refresh if data is stale
    if (wifiOk && g_weatherUpdatedEpoch > 0 &&
        time(nullptr) - (time_t)g_weatherUpdatedEpoch > WEATHER_STALE_SECS) {
        triggerWeatherRefresh();
    }

    // ── Layout ───────────────────────────────────────────────────────────
    const int ICX    = 56;
    const int ICY    = CONTENT_Y + 28;   // moved up to make room for font-7 HI/LO
    const int ICR    = 24;               // reduced from 34 to fit HI/LO in font 7
    const int DX     = 118;
    const int DW     = SCREEN_W - DX - 4;
    const int LEFT_W = DX - 8;           // 110px
    const int MCX    = DX + 157;         // moon center x = 275
    const int MCY    = CONTENT_Y + 38;   // moon center y = 61
    const int MOON_R = 22;

    tft.drawFastVLine(DX - 8, CONTENT_Y + 4, CONTENT_H - 8, COL_THEME_DIM);

    // ── LEFT: weather icon + condition ───────────────────────────────────
    drawWmoIcon(tft, g_current.weather_code, ICX, ICY, ICR, g_themeColor);
    const char *cond = wmoDescription(g_current.weather_code);
    signCenter(tft, cond, LEFT_W / 2, ICY + ICR + 4, SIGN_MD, g_themeColor, COL_BG);

    // ── LEFT: HI / LO in font 7 (7-seg, same style as main temp) ────────
    // Positions tight-fit for ICR=24: condY ends at ~96, loVal ends at ~215
    const int condY  = ICY + ICR + 5;
    const int hiValY = condY + 16 + 4;   // 4px gap after condition text
    const int loValY = hiValY + 59;
    const int tempLblDy = 1;   // HI/LO labels top-aligned, nudged down 2px

    char numBuf[8];

    // HI value: seven-segment digits centred under the icon, with a small
    // themed °F at the top right (not the big mid-height unit).
    char hiBuf[8];
    snprintf(hiBuf, sizeof(hiBuf), "%d", (int)roundf(g_current.today_max));
    int hiW = sevenSegWidth(46, hiBuf);
    int hiX = (LEFT_W - hiW) / 2;
    sevenSegDrawTube(tft, hiBuf, hiX, hiValY + 1, 46, COL_WHITE, colTubeEdge(COL_WHITE));
    tft.drawCircle(hiX + hiW + 4, hiValY + 1 + 8, 2, g_themeColor);
    signText(tft, "F", hiX + hiW + 8, hiValY + 1 + 1, SIGN_MD, g_themeColor, COL_BG);
    snprintf(numBuf, sizeof(numBuf), "%d", (int)roundf(g_current.today_max));
    int hlw = signWidth(tft, "HI", SIGN_SM);
    int hiLblX = hiX - hlw - 7;
    if (hiLblX < 0) hiLblX = 0;
    signText(tft, "HI", hiLblX, hiValY + tempLblDy, SIGN_SM, g_themeColor, COL_BG);

    // LO value with label left-centered
    char loBuf[8];
    snprintf(loBuf, sizeof(loBuf), "%d", (int)roundf(g_current.today_min));
    int loW = sevenSegWidth(46, loBuf);
    int loX = (LEFT_W - loW) / 2;
    sevenSegDrawTube(tft, loBuf, loX, loValY + 1, 46, COL_WHITE, colTubeEdge(COL_WHITE));
    tft.drawCircle(loX + loW + 4, loValY + 1 + 8, 2, g_themeColor);
    signText(tft, "F", loX + loW + 8, loValY + 1 + 1, SIGN_MD, g_themeColor, COL_BG);
    snprintf(numBuf, sizeof(numBuf), "%d", (int)roundf(g_current.today_min));
    int llw = signWidth(tft, "LO", SIGN_SM);
    int loLblX = loX - llw - 7;
    if (loLblX < 0) loLblX = 0;
    signText(tft, "LO", loLblX, loValY + tempLblDy, SIGN_SM, g_themeColor, COL_BG);

    // RIGHT: large temperature
    char buf[24];
    snprintf(buf, sizeof(buf), "%d", (int)roundf(g_current.temp));
    // Keep a 3-character value (-12, 102) clear of the moon column at x=253.
    int tw = sevenSegWidth(47, buf);
    int tx = DX;
    if (tx + tw > 240) tx = 240 - tw;
    sevenSegDrawTube(tft, buf, tx, CONTENT_Y + 13, 47, COL_WHITE, colTubeEdge(COL_WHITE));
    // Small themed °F at the side centre, same 15 px F as HI/LO; the trend
    // arrow takes the top-right spot where the °F used to sit.
    int ux = tx + tw + 2;
    const int unitY = CONTENT_Y + 13 + 47 / 2;   // vertical centre of the digits
    int funitW = signWidth(tft, "F", SIGN_MD);
    // Small themed °F at the side centre (where the trend arrow used to be).
    tft.drawCircle(ux + 2, unitY, 2, g_themeColor);
    signText(tft, "F", ux + 6, unitY - 7, SIGN_MD, g_themeColor, COL_BG);

    // Temperature trend arrow — compare current hour vs next hour. Now at the
    // top right, in the °F's old spot.
    float trend = g_hourly[0].temp - g_hourly[1].temp;
    if (fabsf(trend) >= 1.0f && g_current.valid) {
        int ax = ux + 6 + funitW / 2;
        int ay = CONTENT_Y + 13 + 5;
        if (trend < 0) {
            // Warming up ▲
            tft.fillTriangle(ax, ay - 4, ax - 4, ay + 3, ax + 4, ay + 3, COL_RED);
        } else {
            // Cooling down ▼
            tft.fillTriangle(ax, ay + 4, ax - 4, ay - 3, ax + 4, ay - 3, g_themeColor);
        }
    }

    // Dynamic feels-like label: heat index / wind chill / feels like
    const char *flLabel;
    float flValue;
    getFeelsLike(g_current.temp, g_current.humidity, g_current.wind_speed,
                 &flLabel, &flValue);

    char flBuf[40];
    snprintf(flBuf, sizeof(flBuf), "%s ", flLabel);
    if (flBuf[0] >= 'a' && flBuf[0] <= 'z') flBuf[0] = (char)(flBuf[0] - 'a' + 'A');
    int lw = signText(tft, flBuf, DX, CONTENT_Y + 68, SIGN_SM, g_themeColor, COL_BG);
    snprintf(buf, sizeof(buf), "%d", (int)roundf(flValue));
    // Value nudged 3 px right and down to share the label's baseline.
    int fw = signText(tft, buf, DX + lw + 3, CONTENT_Y + 67, SIGN_BAR, COL_WHITE, COL_BG);
    signText(tft, "\xC2\xB0""F", DX + lw + 3 + fw, CONTENT_Y + 67, SIGN_BAR, g_themeColor, COL_BG);

    // Separator
    tft.drawFastHLine(DX, CONTENT_Y + 84, DW, COL_THEME_DIM);

    // ── Moon — phase name, disk, illumination % (all above separator) ────
    float moonPhase = getMoonPhase();
    float illum     = 0.5f * (1.0f - cosf(moonPhase * 2.0f * 3.14159265f));
    int   illumPct  = (int)(illum * 100.0f + 0.5f);
    float daysToFull = (moonPhase <= 0.5f)
        ? (0.5f - moonPhase) * 29.53f
        : (1.5f - moonPhase) * 29.53f;

    const char *pname = moonPhaseName(moonPhase);
    signCenter(tft, pname, MCX, CONTENT_Y + 4, SIGN_SM, COL_WHITE, COL_BG);

    drawMoonPhase(tft, MCX, MCY, MOON_R, moonPhase);

    // Illumination % — FONT_MD for readability
    snprintf(buf, sizeof(buf), "%d%%", illumPct);
    signCenter(tft, buf, MCX, MCY + MOON_R + 6, SIGN_BAR, COL_WHITE, COL_BG);

    // ── Stats: 2-col × 4-row, label(FONT_SM) + value(FONT_MD) ────
    // SLH=26 fills separator→content-bottom: 4×26=104, y=111→215
    // Left:  UV INDEX | HUMIDITY | WINDSPEED | BAROMETER
    // Right: TO FULL MOON | VISIBILITY | SUNRISE | SUNSET
    //
    // "centered" items: value centered under label
    // "left" items:     label+value left-aligned at column start
    const int SY0 = CONTENT_Y + 88;
    const int SLH = 26;
    const int SCL = DX;
    const int SCR = DX + 94;

    struct StatRow { const char *label; const char *val; bool centered; };
    char v0[24], v1[24], v2[24], v3[24], v4[24], v5[24], v6[24], v7[24];
    snprintf(v0, 24, "%.0f",     g_current.uv_index);
    snprintf(v1, 24, "%d%%",     g_current.humidity);
    snprintf(v2, 24, "%d mph %s",(int)roundf(g_current.wind_speed), windCardinal(g_current.wind_dir));
    snprintf(v3, 24, "%d hPa",   (int)roundf(g_current.pressure));
    float dewPt = calcDewPoint(g_current.temp, g_current.humidity);
    snprintf(v4, 24, "%d\xB0""F", (int)roundf(dewPt));
    snprintf(v5, 24, "%.1f mi",  g_current.visibility);
    snprintf(v6, 24, "%s",       g_daily[0].sunrise[0] ? g_daily[0].sunrise : "--:--");
    snprintf(v7, 24, "%s",       g_daily[0].sunset[0]  ? g_daily[0].sunset  : "--:--");

    StatRow left[4] = {
        { "UV INDEX",    v0, false },
        { "HUMIDITY",    v1, false },
        { "WINDSPEED",   v2, false },
        { "BAROMETER",   v3, false },
    };
    StatRow right[4] = {
        { "DEW POINT",    v4, false },
        { "VISIBILITY",   v5, false },
        { "SUNRISE",      v6, false },
        { "SUNSET",       v7, false },
    };

    for (int i = 0; i < 4; i++) {
        int ly = SY0 + i * SLH;
        int vy = ly + 8;

        // Left column
        signText(tft, left[i].label, SCL, ly - 2, SIGN_SM, g_themeColor, COL_BG);
        signText(tft, left[i].val, SCL, vy + 2, SIGN_BAR, COL_WHITE, COL_BG);

        // Right column
        signText(tft, right[i].label, SCR, ly - 2, SIGN_SM, g_themeColor, COL_BG);
        signText(tft, right[i].val, SCR, vy + 2, SIGN_BAR, COL_WHITE, COL_BG);
    }
}
