#include "screen_ews.h"
#include "../theme.h"
#include "../widgets.h"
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
        bodyTextCenter(tft, "Fetching AEWS data...", SCREEN_W / 2, 108, g_themeColor);
        return;
    }

    if (!s_fetchedOnce && !wifiOk) {
        bodyTextCenter(tft, "AEWS offline", SCREEN_W / 2, 104, g_themeColor);
        return;
    }

    // ── Layout ────────────────────────────────────────────────────────────
    const int cx = SCREEN_W / 2;
    int y = CONTENT_Y + 4;
    uint16_t lc = levelColor(s_level);

    // Subtitle
    const char *sub = "APOCALYPSE EARLY WARNING SYSTEM";
    smallTextCenter(tft, sub, cx, y, g_themeColor);

    // ── Big level number ──────────────────────────────────────────────────
    y += 14;
    char lvl[4]; snprintf(lvl, sizeof(lvl), "%d", s_level);
    heroNumBegin(tft, lc, COL_BG);
    int lw = tft.textWidth(lvl);
    heroNumDraw(tft, lvl, cx - lw / 2, y, lc, COL_BG, COL_THEME_DIM);
    heroNumEnd(tft);

    // "/5" alongside
    bodyLarge(tft, "/5", cx + lw / 2 + 6, y + 18, lc);

    // ── Alert status word ─────────────────────────────────────────────────
    y += 52;
    bodyLargeCenter(tft, s_alert, cx, y, lc);

    // ── Z-score ───────────────────────────────────────────────────────────
    // 31 px clears the 26 px status word above (its ink hangs 4 px below the
    // cursor); the divider below gives the 3 px back so the stats do not move.
    y += 31;
    char zbuf[16];
    snprintf(zbuf, sizeof(zbuf), "%+.2f z", (double)s_zScore);
    bodyTextCenter(tft, zbuf, cx, y, COL_WHITE);

    // ── Divider ───────────────────────────────────────────────────────────
    y += 17;
    tft.drawFastHLine(20, y, SCREEN_W - 40, COL_THEME_DIM);

    // ── Stats (two rows, two columns) ────────────────────────────────────
    y += 8;
    const int col1x = 16;
    const int col2x = 168;

    auto drawStatRow = [&](int x, const char *label, const char *value, uint16_t vcol) {
        int lw2 = bodyText(tft, label, x, y, g_themeColor);
        bodyText(tft, value, x + lw2 + 6, y, vcol);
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
    char upd[64];
    snprintf(upd, sizeof(upd), "Updated %s", s_updated);
    smallText(tft, upd, 16, y, g_themeColor);

    // Credit under the right-hand stat column (Deviation). No second timestamp:
    // at 8 px there is no room for it beside the credit, and it duplicated the
    // "Updated" clock anyway.
    smallText(tft, "ADS-B Exchange", col2x, y, g_themeColor);
    // Worker sync time, bare and right-aligned: fits in the space after the
    // credit (a "SYNC " prefix does not).
    smallText(tft, s_sync, SCREEN_W - 10 - smallWidth(tft, s_sync), y, g_themeColor);
}

// ── Tap — force refresh ──────────────────────────────────────────────────────
void screenEwsTap(TFT_eSPI &tft, int16_t x, int16_t y, bool wifiOk) {
    if (y <= TOPBAR_H && wifiOk) {
        s_forceRefresh = true;
        s_fetchedMs = 0;
    }
}
