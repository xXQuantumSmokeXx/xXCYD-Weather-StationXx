#include "screen_ews.h"
#include "../theme.h"
#include "../widgets.h"
#include "../signfont.h"
#include "../sevenseg.h"
#include "../../config/config.h"
#include "../../modules/location.h"
#include "../../modules/time_sync.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstring>

#define EWS_CACHE_MS  (35UL * 60UL * 1000UL)   // 35 min (EWS refreshes every 30)
#define EWS_URL       "http://quantum-meteor.qsmoke.workers.dev/ews"

// ── Display data ─────────────────────────────────────────────────────────────
static int     s_level       = 1;
static char    s_alert[12]   = "normal";
static float   s_zScore      = 0.0f;
static int     s_jets        = 0;
static int     s_baseline    = 0;
static int     s_tracked     = 0;
static char    s_updated[32] = "--";
static bool    s_fetchedOnce = false;
static unsigned long s_fetchedMs = 0;
static unsigned long s_lastAttempt = 0;   // retry backoff
static bool    s_forceRefresh = false;
static char    s_sync[10]    = "--:--";
bool g_ewsPending = false;

// ── Helpers ─────────────────────────────────────────────────────────────────
static bool stale() {
    if (!s_fetchedOnce) return millis() - s_lastAttempt > 30000UL;   // retry backoff
    if (s_forceRefresh) return true;
    // A failed refresh must not re-fetch on every redraw.
    return (millis() - s_fetchedMs > EWS_CACHE_MS) &&
           (millis() - s_lastAttempt > 60000UL);
}

static void stampSync() {
    char t[10]; timeGetShort(t);
    snprintf(s_sync, sizeof(s_sync), "%s", t);
}

// ── Level color ──────────────────────────────────────────────────────────────
// Green (1) → amber (3) → red (5)
static uint16_t levelColor(int level) {
    switch (level) {
        case 1:  return 0x07E0u;   // green
        case 2:  return 0x9FE0u;   // yellow-green
        case 3:  return COL_AMBER; // amber
        case 4:  return 0xFC00u;   // orange
        case 5:  return COL_RED;   // red
        default: return COL_WHITE;
    }
}

// ── Format comma-separated number into buf ───────────────────────────────────
static void fmtCount(int n, char *buf, size_t len) {
    if (n >= 1000000) {
        snprintf(buf, len, "%d,%03d,%03d", n / 1000000, (n / 1000) % 1000, n % 1000);
    } else if (n >= 1000) {
        snprintf(buf, len, "%d,%03d", n / 1000, n % 1000);
    } else {
        snprintf(buf, len, "%d", n);
    }
}

// ── Fetch from Quantum-Meteor Worker ────────────────────────────────────────
bool ewsFetch(bool wifiOk) {
    s_lastAttempt = millis();
    if (!wifiOk || !WiFi.isConnected()) return false;

    Serial.println("[EWS] fetching...");

    WiFiClient client;
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(client, EWS_URL)) {
        Serial.println("[EWS] begin fail");
        return false;
    }

    int code = http.GET();
    if (code != 200) {
        Serial.printf("[EWS] HTTP %d\n", code);
        http.end();
        return false;
    }

    // Lightweight — full response is ~300 bytes, safe for a small JsonDocument
    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, http.getStream());
    http.end();

    if (err) {
        Serial.printf("[EWS] JSON: %s\n", err.c_str());
        return false;
    }

    s_level    = doc["level"]    | 1;
    s_zScore   = doc["z"]        | 0.0f;
    s_jets     = doc["jets"]     | 0;
    s_baseline = doc["baseline"] | 0;
    s_tracked  = doc["tracked"]  | 0;

    const char *alert = doc["alert"] | "normal";
    strncpy(s_alert, alert, sizeof(s_alert) - 1);
    s_alert[sizeof(s_alert) - 1] = '\0';
    // Capitalize first letter for display
    if (s_alert[0] >= 'a' && s_alert[0] <= 'z') s_alert[0] -= 32;

    // Parse ISO-8601 UTC → local time.
    // EWS returns e.g. "2026-07-23T14:59:50+00:00"
    const char *upd = doc["updated"] | "";
    if (upd && strlen(upd) >= 16) {
        int hh = (upd[11] - '0') * 10 + (upd[12] - '0');
        int mm = (upd[14] - '0') * 10 + (upd[15] - '0');
        int offsetHr = g_location.utcOffset / 3600;
        int localHr  = (hh + offsetHr + 24) % 24;
        snprintf(s_updated, sizeof(s_updated), "%02d:%02d local", localHr, mm);
    } else {
        strncpy(s_updated, "--:--", sizeof(s_updated));
    }

    s_fetchedMs   = millis();
    s_fetchedOnce = true;
    stampSync();

    Serial.printf("[EWS] done: level %d, %d jets, z=%.2f\n", s_level, s_jets, s_zScore);
    return true;
}

// ── Draw ─────────────────────────────────────────────────────────────────────
void screenEwsDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "AEWS", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 5, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    bool doFetch = (s_forceRefresh || stale()) && wifiOk && !g_ewsPending;
    s_forceRefresh = false;

    if (doFetch) {
        triggerEwsFetch();
    }

    if (!s_fetchedOnce && g_ewsPending) {
        signCenter(tft, "Fetching AEWS data...", SCREEN_W / 2, 108, SIGN_MD, g_themeColor, COL_BG);
        return;
    }

    if (!s_fetchedOnce && !wifiOk) {
        signCenter(tft, "AEWS offline", SCREEN_W / 2, 104, SIGN_MD, g_themeColor, COL_BG);
        return;
    }

    // ── Layout ────────────────────────────────────────────────────────────
    const int cx = SCREEN_W / 2;
    int y = CONTENT_Y + 4;
    uint16_t lc = levelColor(s_level);

    // Subtitle
    const char *sub = "APOCALYPSE EARLY WARNING SYSTEM";
    signCenter(tft, sub, cx, y - 2, SIGN_SM, g_themeColor, COL_BG);

    // ── Big level number ──────────────────────────────────────────────────
    y += 14;
    char lvl[4]; snprintf(lvl, sizeof(lvl), "%d", s_level);

    // Centre the "N/5" unit by its ink: a 7-seg "1" only lights the right
    // verticals, so centring the glyph box pushed the whole unit left.
    const char *slash5 = "/5";
    int inkL = sevenSegInkX0(47, lvl), inkR = sevenSegInkX1(47, lvl);
    int sw = signWidth(tft, slash5, SIGN_LG);
    int total = (inkR - inkL) + 6 + sw;
    int lx = cx - total / 2 - inkL;
    sevenSegDrawTube(tft, lvl, lx, y + 1, 47, lc, colTubeEdge(lc));
    signText(tft, slash5, lx + inkR + 6, y + 16, SIGN_LG, lc, COL_BG);

    // ── Alert status word ─────────────────────────────────────────────────
    y += 52;
    signCenter(tft, s_alert, cx, y - 2, SIGN_LG, lc, COL_BG);

    // ── Z-score ───────────────────────────────────────────────────────────
    // 31 px clears the 26 px status word above (its ink hangs 4 px below the
    // cursor); the divider below gives the 3 px back so the stats do not move.
    y += 31;
    char zbuf[16];
    snprintf(zbuf, sizeof(zbuf), "%+.2f z", (double)s_zScore);
    signCenter(tft, zbuf, cx, y + 1, SIGN_MD, COL_WHITE, COL_BG);

    // ── Divider ───────────────────────────────────────────────────────────
    y += 17;
    tft.drawFastHLine(20, y, SCREEN_W - 40, COL_THEME_DIM);

    // ── Stats (two rows, two columns) ────────────────────────────────────
    y += 8;
    const int col1x = 16;
    const int col2x = 160;

    auto drawStatRow = [&](int x, const char *label, const char *value, uint16_t vcol) {
        // 10 px, same as the footer line.
        int lw2 = signText(tft, label, x, y + 1, SIGN_SM, g_themeColor, COL_BG);
        signText(tft, value, x + lw2 + 6, y + 1, SIGN_SM, vcol, COL_BG);
    };

    char buf[16];

    // Row 1: Jets Airborne | Tracked
    fmtCount(s_jets, buf, sizeof(buf));
    drawStatRow(col1x, "Jets:", buf, COL_WHITE);

    fmtCount(s_tracked, buf, sizeof(buf));
    drawStatRow(col2x, "Tracked:", buf, COL_WHITE);

    y += 20;

    // Row 2: Baseline | Deviation
    fmtCount(s_baseline, buf, sizeof(buf));
    drawStatRow(col1x, "Baseline:", buf, COL_WHITE);

    int dev = s_jets - s_baseline;
    snprintf(buf, sizeof(buf), "%+d", dev);
    drawStatRow(col2x, "Deviation:", buf, (dev > 0) ? COL_AMBER : COL_WHITE);

    // ── Bottom: update info ───────────────────────────────────────────────
    y += 24;
    // "Updated 05:59 local" - the time value itself is white, the words are
    // theme-coloured, same on the sync clock at the right.
    {
        int x = 16;
        x += signText(tft, "Updated ", x, y + 3, SIGN_SM, g_themeColor, COL_BG);
        char tval[16];
        size_t ti = 0;
        while (s_updated[ti] && s_updated[ti] != ' ' && ti < sizeof(tval) - 1) {
            tval[ti] = s_updated[ti];
            ti++;
        }
        tval[ti] = '\0';
        x += signText(tft, tval, x, y + 3, SIGN_SM, COL_WHITE, COL_BG);
        const char *rest = s_updated + ti;
        if (*rest) signText(tft, rest, x, y + 3, SIGN_SM, g_themeColor, COL_BG);
    }

    // Credit under the right-hand stat column (Deviation). No second timestamp:
    // at 8 px there is no room for it beside the credit, and it duplicated the
    // "Updated" clock anyway.
    // 10 px Orbitron is 108 px wide: at col2x=168 it ran into the right-aligned
    // sync time, so the credit starts where the Update text leaves room.
    signText(tft, "ADS-B Exchange", 150, y + 3, SIGN_SM, g_themeColor, COL_BG);
    // Worker sync time, bare and right-aligned: fits in the space after the
    // credit (a "SYNC " prefix does not).
    signText(tft, s_sync, SCREEN_W - 10 - signWidth(tft, s_sync, SIGN_SM), y + 3,
             SIGN_SM, COL_WHITE, COL_BG);
}

// ── Tap — force refresh ──────────────────────────────────────────────────────
void screenEwsTap(TFT_eSPI &tft, int16_t x, int16_t y, bool wifiOk) {
    if (y <= TOPBAR_H && wifiOk) {
        s_forceRefresh = true;
        s_fetchedMs = 0;
    }
}
