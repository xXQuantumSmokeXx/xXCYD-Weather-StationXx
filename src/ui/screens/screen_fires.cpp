#include "screen_fires.h"
#include "../theme.h"
#include "../widgets.h"
#include "../signfont.h"
#include "../../config/config.h"
#include "../../modules/location.h"
#include "../../modules/time_sync.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <StreamString.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <cstring>
#include <ctime>

#define FIRE_CACHE_MS (15UL * 60UL * 1000UL)
#define FIRE_MAX 40
#define FIRE_ROW_H 14

// ── Raw merge struct (temporary, used during fetch + merge only) ─────────────
struct RawFire {
    char irwinId[40];
    char name[60];
    char state[4];
    double acres;
    char cause[20];
    double pctCont;
    long long discMs;
    bool isLarge;    // >= 10k acres — sorted first
    bool hasGeo;
    float lat;
    float lon;
};

// ── Display struct (populated after merge, used by draw) ─────────────────────
struct FireItem {
    char title[70];
    char when[8];
    int16_t lat100;
    int16_t lon100;
    uint16_t acresK;
};

static FireItem s_fires[FIRE_MAX];
static int s_fireCount = 0;   // rows in the list: open fires, then past ones
static int s_openCount = 0;   // leading rows that are open - what MAP plots
static bool s_fetchedOnce = false;
static unsigned long s_fetchedMs = 0;
static unsigned long s_lastAttempt = 0;   // retry backoff
static bool s_forceRefresh = false;
static int  s_scrollOff = 0;
static char s_sync[18] = "--:--";
bool g_firesPending = false;

static void copyFit(const char *src, char *dst, size_t len) {
    if (!src || len == 0) return;
    strncpy(dst, src, len - 1);
    dst[len - 1] = '\0';
}

// POOState is "US-CA" format — strip "US-" prefix to just "CA"
static void copyState(const char *src, char *dst, size_t len) {
    if (!src) { dst[0] = '\0'; return; }
    const char *st = src;
    if (strlen(src) >= 5 && src[0] == 'U' && src[1] == 'S' && src[2] == '-')
        st = src + 3;
    copyFit(st, dst, len);
}

static String fitText(TFT_eSPI &tft, const char *src, int maxPx) {
    String out(src ? src : "");
    if (tft.textWidth(out) <= maxPx) return out;
    while (out.length() > 2) {
        out.remove(out.length() - 1);
        String c = out + "..";
        if (tft.textWidth(c) <= maxPx) return c;
    }
    return String("..");
}

// Row title is "<name> [ST] (12 ac) <cause ...>".  The state tag and the
// acreage are drawn white; name, cause and containment stay theme-coloured.
static void drawFireTitle(TFT_eSPI &tft, const char *s, int x, int y) {
    signBegin(tft, SIGN_SM);
    const int len = (int)strlen(s);
    int run = 0, cx = x;
    auto emit = [&](int from, int to, uint16_t col) {
        if (to <= from) return;
        String t = String(s).substring(from, to);
        tft.setTextColor(col, COL_BG);
        tft.setCursor(cx, y);
        int w = tft.textWidth(t);
        tft.print(t);
        cx += w;
    };
    for (int i = 1; i < len; i++) {
        int tokEnd = 0;
        if (s[i] == ' ' && i + 1 < len) {
            if (s[i + 1] == '[') {
                int j = i + 2;
                while (j < len && j < i + 8 && s[j] != ']') j++;
                if (j < len && s[j] == ']') tokEnd = j + 1;
            } else if (s[i + 1] == '(') {
                int j = i + 2;
                while (j < len && s[j] != ')') j++;
                if (j < len && j >= i + 6 &&
                    s[j - 1] == 'c' && s[j - 2] == 'a' && s[j - 3] == ' ' &&
                    s[j - 4] >= '0' && s[j - 4] <= '9') tokEnd = j + 1;
            }
        }
        if (tokEnd == 0) continue;
        emit(run, i, g_themeColor);
        emit(i, tokEnd, COL_WHITE);
        run = tokEnd;
        i = tokEnd - 1;
    }
    emit(run, len, g_themeColor);
    signEnd(tft);
}

static bool stale() {
    // First load: go almost immediately. The old 30 s floor meant a board that
    // booted straight onto MAP (or this page) drew an empty list and then sat
    // there - no fetch in flight, nothing to trigger a repaint. Once an attempt
    // has failed, fall back to the old 30 s backoff.
    if (!s_fetchedOnce) {
        if (s_lastAttempt == 0) return millis() > 3000UL;
        return millis() - s_lastAttempt > 30000UL;
    }
    if (s_forceRefresh) return true;
    // A failed refresh must not re-fetch on every redraw.
    return (millis() - s_fetchedMs > FIRE_CACHE_MS) &&
           (millis() - s_lastAttempt > 60000UL);
}

static void stampSync() {
    char t[10];
    timeGetShort(t);
    snprintf(s_sync, sizeof(s_sync), "Updated %s", t);
}

// Format "1234" → "1,234" for acreage display
static void fmtAcres(double acres, char *out, size_t len) {
    if (acres < 1) { snprintf(out, len, ""); return; }
    long a = (long)acres;
    if (a >= 1000000)
        snprintf(out, len, "%ld,%03ld,%03ld ac", a / 1000000, (a / 1000) % 1000, a % 1000);
    else if (a >= 1000)
        snprintf(out, len, "%ld,%03ld ac", a / 1000, a % 1000);
    else
        snprintf(out, len, "%ld ac", a);
}

// ── Main fetch — worker task entry point ─────────────────────────────────────
static void formatFireTitle(const RawFire &r, FireItem &fi) {
    // Shorten only the excessively long "Undetermined"
    const char *cs = r.cause;
    if (strcmp(r.cause, "Undetermined") == 0) cs = "Unknown";

    char acBuf[16];
    fmtAcres(r.acres, acBuf, sizeof(acBuf));

    char titleBuf[70];
    int off = snprintf(titleBuf, sizeof(titleBuf), "%s", r.name);
    if (r.state[0] && off < (int)sizeof(titleBuf) - 6)
        off += snprintf(titleBuf + off, sizeof(titleBuf) - off, " [%s]", r.state);
    if (acBuf[0] && off < (int)sizeof(titleBuf) - (int)strlen(acBuf) - 3)
        off += snprintf(titleBuf + off, sizeof(titleBuf) - off, " (%s)", acBuf);
    if (r.pctCont < 0) {
        if (cs[0] && off < (int)sizeof(titleBuf) - 20)
            snprintf(titleBuf + off, sizeof(titleBuf) - off, " %s", cs);
    } else if (cs[0] && off < (int)sizeof(titleBuf) - 34)
        off += snprintf(titleBuf + off, sizeof(titleBuf) - off,
                        " %s %.0f%% contained", cs, r.pctCont);
    else if (off < (int)sizeof(titleBuf) - 18)
        off += snprintf(titleBuf + off, sizeof(titleBuf) - off,
                        " %.0f%% contained", r.pctCont);
    copyFit(titleBuf, fi.title, sizeof(fi.title));

    // Format discovery date as MM-DD
    int month = 0, day = 0;
    if (r.discMs > 0) {
        time_t tt = (time_t)(r.discMs / 1000LL);
        struct tm *ti = gmtime(&tt);
        if (ti) { month = ti->tm_mon + 1; day = ti->tm_mday; }
    }
    if (month > 0 && day > 0)
        snprintf(fi.when, sizeof(fi.when), "%02d-%02d", month, day);
    else
        copyFit("--", fi.when, sizeof(fi.when));
}

bool firesFetch(bool wifiOk) {
    s_lastAttempt = millis();
    if (!wifiOk || !WiFi.isConnected()) {
        return false;
    }

    // The Worker runs both ArcGIS queries, merges, dedupes by IrwinID and
    // sorts newest-first; the device gets one finished list in ~5 KB.
    WiFiClient client;
    HTTPClient http;
    http.begin(client, "http://quantum-meteor.qsmoke.workers.dev/fire");
    http.setTimeout(15000);
    int code = http.GET();
    if (code != 200) { http.end(); return false; }

    StreamString ss;
    http.writeToStream(&ss);
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, ss.c_str())) return false;
    JsonArray arr = doc["items"].as<JsonArray>();
    if (arr.isNull()) return false;
    Serial.printf("[FIRE] payload %u bytes, %u items\n", (unsigned)ss.length(), (unsigned)arr.size());

    // "older" tops the page up with the most recent fires that are no longer
    // open. Appended after the open ones and never plotted on MAP.
    int count = 0;
    JsonArray older = doc["older"].as<JsonArray>();
    const int nOpen = min((int)arr.size(), FIRE_MAX);
    const int nAll  = min(nOpen + (int)older.size(), FIRE_MAX);
    while (count < nAll) {
        JsonObject it = count < nOpen ? arr[count] : older[count - nOpen];
        RawFire r = {};
        copyFit(it["n"] | "Unknown Fire", r.name, sizeof(r.name));
        copyFit(it["s"] | "", r.state, sizeof(r.state));
        r.acres   = it["ac"] | 0.0;
        copyFit(it["c"] | "", r.cause, sizeof(r.cause));
        r.pctCont = it["pc"] | -1.0;            // not reported yet
        r.discMs  = it["t"]  | 0LL;
        r.hasGeo  = !it["la"].isNull() && !it["lo"].isNull();
        if (r.hasGeo) {
            r.lat = it["la"] | 0.0f;
            r.lon = it["lo"] | 0.0f;
        }
        FireItem &fi = s_fires[count];
        formatFireTitle(r, fi);
        if (r.hasGeo) {
            fi.lat100 = (int16_t)(r.lat * 100.0f + (r.lat >= 0 ? 0.5f : -0.5f));
            fi.lon100 = (int16_t)(r.lon * 100.0f + (r.lon >= 0 ? 0.5f : -0.5f));
        } else {
            fi.lat100 = fi.lon100 = 0;
        }
        double ak = r.acres / 1000.0;
        fi.acresK = ak > 65535.0 ? 65535 : (uint16_t)(ak + 0.5);
        count++;
    }

    s_fireCount = count;
    s_openCount = nOpen;
    s_fetchedOnce = true;
    // An empty result is still an attempt: stamp it so stale() backs off for
    // the cache window instead of re-fetching on every redraw (Phase 0).
    s_fetchedMs = millis();
    if (count > 0) stampSync();
    return count > 0;
}

// ── Draw ─────────────────────────────────────────────────────────────────────
static void drawFireList(TFT_eSPI &tft) {
    const int HEADER_H = 22;
    char hdr[32];
    snprintf(hdr, sizeof(hdr), "OPEN WILDFIRES: %d", s_openCount);
    signText(tft, hdr, 8, CONTENT_Y + 5, SIGN_SM, COL_WHITE, COL_BG);
    signText(tft, s_sync, SCREEN_W - 6 - signWidth(tft, s_sync, SIGN_SM), CONTENT_Y + 5,
             SIGN_SM, COL_WHITE, COL_BG);
    tft.drawFastHLine(0, CONTENT_Y + HEADER_H - 4, SCREEN_W, g_themeColor);

    int perPage = (CONTENT_H - HEADER_H) / FIRE_ROW_H;
    int curY = CONTENT_Y + HEADER_H;
    int bottomY = SCREEN_H - BOTBAR_H;

    for (int i = s_scrollOff; i < s_fireCount; i++) {
        if (curY + FIRE_ROW_H > bottomY) break;
        int y = curY;
        // Hairline between the open fires and the past ones.
        if (i == s_openCount && i > s_scrollOff)
            tft.drawFastHLine(4, y, SCREEN_W - 8, COL_THEME_DIM);
        signBegin(tft, SIGN_SM);
        int dateW = tft.textWidth(s_fires[i].when);
        int dateX = SCREEN_W - dateW - 4;
        String title = fitText(tft, s_fires[i].title, dateX - 6);
        signEnd(tft);
        drawFireTitle(tft, title.c_str(), 4, y + 2);
        signText(tft, s_fires[i].when, dateX, y + 2, SIGN_SM, g_themeColor, COL_BG);
        curY += FIRE_ROW_H;
    }

}

void screenFiresDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawTopbar(tft, g_location.valid ? g_location.city : "", "FIRES", timeStr, wifiOk);
    drawBottombar(tft, dateStr, 6, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    bool doFetch = (s_forceRefresh || stale()) && wifiOk && !g_firesPending;
    s_forceRefresh = false;

    if (doFetch) {
        triggerFiresFetch();
    }

    if (s_fireCount > 0) {
        drawFireList(tft);
    } else if (g_firesPending) {
        signCenter(tft, "Fetching fires...", SCREEN_W / 2, 108, SIGN_MD, g_themeColor, COL_BG);
    } else {
        signCenter(tft, wifiOk ? "No open wildfire data" : "Fires offline",
                   SCREEN_W / 2, 104, SIGN_MD, g_themeColor, COL_BG);
    }
}

void screenFiresTap(TFT_eSPI &tft, int16_t x, int16_t y, bool wifiOk) {
    if (y <= TOPBAR_H && wifiOk) {
        s_forceRefresh = true;
        s_fetchedMs = 0;
        s_scrollOff = 0;
    }
}

void screenFiresSwipe(int dir) {
    int headerH = 22;
    int perPage = (CONTENT_H - headerH) / FIRE_ROW_H;
    int maxOff = s_fireCount - perPage;
    if (maxOff < 0) maxOff = 0;

    if (dir > 0) {
        s_scrollOff += perPage;
        if (s_scrollOff > maxOff) s_scrollOff = maxOff;
    } else {
        s_scrollOff -= perPage;
        if (s_scrollOff < 0) s_scrollOff = 0;
    }
}

// ── MAP page accessors ───────────────────────────────────────────────────────
int firesGetMapPoints(FireMapPoint *out, int max) {
    int n = 0;
    for (int i = 0; i < s_openCount && n < max; i++) {
        if (s_fires[i].lat100 == 0 && s_fires[i].lon100 == 0) continue;
        out[n].lat100 = s_fires[i].lat100;
        out[n].lon100 = s_fires[i].lon100;
        out[n].acresK = s_fires[i].acresK;
        n++;
    }
    return n;
}

bool firesMapStale()    { return stale(); }
void firesMapForceRefresh() { s_fetchedMs = 0; s_lastAttempt = 0; }
