#include "location.h"
#include "../config/nvs_config.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClient.h>
#include <StreamString.h>
#include <ArduinoJson.h>
#include <cstring>

Location g_location;

// ── Display alias ─────────────────────────────────────────────────────────
// The city shows in every top bar and lands in every screenshot, so the
// published gallery needs a name that isn't the home address. The alias
// replaces the label only — lat/lon, timezone and API calls keep the real
// location in NVS.
void locationApplyAlias() {
    char alias[sizeof(g_location.city)] = {};
    nvsGetStr("city_alias", alias, sizeof(alias));
    if (!alias[0]) return;
    strncpy(g_location.city, alias, sizeof(g_location.city) - 1);
    g_location.city[sizeof(g_location.city) - 1] = '\0';
}

void locationSetAlias(const char *alias) {
    nvsPutStr("city_alias", alias ? alias : "");
    if (alias && alias[0]) {
        strncpy(g_location.city, alias, sizeof(g_location.city) - 1);
        g_location.city[sizeof(g_location.city) - 1] = '\0';
    } else {
        nvsGetStr("loc_city", g_location.city, sizeof(g_location.city));
    }
}

void locationLoad() {
    g_location.lat   = nvsGetFloat("loc_lat", 0);
    g_location.lon   = nvsGetFloat("loc_lon", 0);
    nvsGetStr("loc_city",   g_location.city,   sizeof(g_location.city));
    nvsGetStr("loc_region", g_location.region, sizeof(g_location.region));
    nvsGetStr("loc_tz",     g_location.tz,     sizeof(g_location.tz));
    g_location.utcOffset = nvsGetInt("loc_offset", 0);
    g_location.valid = (g_location.lat != 0 || g_location.lon != 0);
    locationApplyAlias();
}

bool locationFetch() {
    // Cloudflare already knows where the request came from (cf.latitude etc.),
    // so the Worker answers with the caller's own coordinates — no third-party
    // geo service involved.
    WiFiClient client;
    HTTPClient http;
    http.begin(client, "http://quantum-meteor.qsmoke.workers.dev/geo");
    http.setTimeout(10000);
    int code = http.GET();
    if (code != 200) { http.end(); return false; }

    StreamString ss;
    http.writeToStream(&ss);
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, ss.c_str())) return false;

    float lat = doc["lat"] | 0.0f;
    float lon = doc["lon"] | 0.0f;
    if (lat == 0.0f && lon == 0.0f) return false;

    g_location.lat = lat;
    g_location.lon = lon;
    strncpy(g_location.city,   doc["city"]   | "", sizeof(g_location.city)   - 1);
    strncpy(g_location.region, doc["region"] | "", sizeof(g_location.region) - 1);
    strncpy(g_location.tz,     doc["tz"]     | "", sizeof(g_location.tz)     - 1);
    g_location.utcOffset = doc["offset"] | 0;
    g_location.valid = true;

    nvsPutFloat("loc_lat",    g_location.lat);
    nvsPutFloat("loc_lon",    g_location.lon);
    nvsPutStr("loc_city",     g_location.city);
    nvsPutStr("loc_region",   g_location.region);
    nvsPutStr("loc_tz",       g_location.tz);
    nvsPutInt("loc_offset",   g_location.utcOffset);
    locationApplyAlias();      // a refresh must not undo the display name
    return true;
}

bool locationZipLookup(const char *zip, float *lat, float *lon,
                       char *city, size_t cityLen, char *region, size_t regionLen,
                       char *tz, size_t tzLen, int *utcOffset) {
    if (!zip || strlen(zip) != 5) return false;

    // Open-Meteo geocoding over plain HTTP like the other Open-Meteo calls on
    // the device (TLS is too heavy for this stack).
    char url[224];
    snprintf(url, sizeof(url),
             "http://geocoding-api.open-meteo.com/v1/search?name=%s&count=1"
             "&countryCode=US&language=en&format=json", zip);
    WiFiClient client;
    HTTPClient http;
    if (!http.begin(client, url)) return false;
    http.setTimeout(10000);
    http.addHeader("User-Agent", "CYD-Weather/1.0");
    http.addHeader("Accept-Encoding", "identity");
    int code = http.GET();
    if (code != 200) { http.end(); return false; }
    String body = http.getString();
    http.end();

    JsonDocument doc;
    if (deserializeJson(doc, body)) return false;
    JsonArray results = doc["results"].as<JsonArray>();
    if (results.isNull() || results.size() == 0) return false;

    JsonObject r = results[0];
    *lat = r["latitude"]  | 0.0f;
    *lon = r["longitude"] | 0.0f;
    if (*lat == 0.0f && *lon == 0.0f) return false;
    if (city) {
        strncpy(city, r["name"] | "", cityLen - 1);
        city[cityLen - 1] = '\0';
    }
    if (region) {
        strncpy(region, r["admin1"] | "", regionLen - 1);
        region[regionLen - 1] = '\0';
    }
    if (tz) {
        strncpy(tz, r["timezone"] | "", tzLen - 1);
        tz[tzLen - 1] = '\0';
    }
    // The geocoding reply carries the IANA zone but no offset; the forecast
    // endpoint's timezone=auto block supplies utc_offset_seconds for the point.
    if (utcOffset) {
        *utcOffset = 0;
        char u2[160];
        snprintf(u2, sizeof(u2),
                 "http://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
                 "&current=temperature_2m&timezone=auto", *lat, *lon);
        WiFiClient c2;
        HTTPClient h2;
        if (h2.begin(c2, u2)) {
            h2.setTimeout(8000);
            h2.addHeader("User-Agent", "CYD-Weather/1.0");
            h2.addHeader("Accept-Encoding", "identity");
            if (h2.GET() == 200) {
                JsonDocument d2;
                if (!deserializeJson(d2, h2.getString()))
                    *utcOffset = d2["utc_offset_seconds"] | 0;
            }
            h2.end();
        }
    }
    return true;
}

bool locationSetZip(const char *zip) {
    float lat, lon;
    char city[32] = {}, region[32] = {}, tz[48] = {};
    int off = 0;
    if (!locationZipLookup(zip, &lat, &lon, city, sizeof(city),
                           region, sizeof(region), tz, sizeof(tz), &off)) return false;

    g_location.lat = lat;
    g_location.lon = lon;
    strncpy(g_location.city,   city,   sizeof(g_location.city)   - 1);
    strncpy(g_location.region, region, sizeof(g_location.region) - 1);
    strncpy(g_location.tz,     tz,     sizeof(g_location.tz)     - 1);
    g_location.utcOffset = off;
    g_location.valid = true;

    nvsPutFloat("loc_lat",    g_location.lat);
    nvsPutFloat("loc_lon",    g_location.lon);
    nvsPutStr("loc_city",     g_location.city);
    nvsPutStr("loc_region",   g_location.region);
    nvsPutStr("loc_tz",       g_location.tz);
    nvsPutInt("loc_offset",   g_location.utcOffset);
    nvsPutStr("city_alias",   "");   // the typed location shows its own name
    return true;
}

bool locationSetAuto() {
    nvsPutStr("city_alias", "");
    return locationFetch();
}
