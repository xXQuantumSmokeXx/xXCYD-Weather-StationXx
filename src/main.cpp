#include <Arduino.h>
#include <TFT_eSPI.h>
#include <WiFi.h>
#include <math.h>
#include <time.h>
#include <esp_sleep.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>

#include "config/config.h"
#include "config/nvs_config.h"
#include "modules/brightness.h"
#include "modules/wifi_config.h"
#include "ui/theme.h"
#include "ui/theme_color.h"
#include "ui/widgets.h"
#include "ui/signfont.h"
#include "touch/touch.h"
#include "modules/location.h"
#include "modules/time_sync.h"
#include "modules/weather.h"
#include "ui/screens/screen_current.h"
#include "ui/screens/screen_hourly.h"
#include "ui/screens/screen_forecast.h"
#include "ui/screens/screen_settings.h"
#include "ui/screens/screen_solar.h"
#include "ui/screens/screen_fireteam.h"
#include "ui/screens/screen_fires.h"
#include "ui/screens/screen_usgs.h"
#include "ui/screens/screen_outages.h"
#include "ui/screens/screen_volcanoes.h"
#include "ui/screens/screen_news.h"
#include "ui/screens/screen_ews.h"
#include "ui/screens/screen_planner.h"
#include "ui/screens/screen_map.h"
#include "ui/screens/screen_map2.h"
#include "modules/screenshot.h"

static TFT_eSPI tft;

// Screenshot framebuffer — allocated once, before WiFi/TLS fragment the heap.
static TFT_eSprite *s_capSpr = nullptr;
static bool         s_capReady = false;


// ── App state ─────────────────────────────────────────────────────────────
static int           s_screen         = 0;
static bool          s_needsRedraw    = true;
static bool          s_wifiOk         = false;
static unsigned long s_lastWeatherAttempt  = 0;    // cooldown timer to prevent tight retry loops
static int           s_lastWeatherHour     = -1;   // hour (0-23) of last weather fetch
static unsigned long s_lastMinute          = 0;
static unsigned long s_lastAutoRotate      = 0;
static unsigned long s_lastTouchMs         = 0;    // sleep timer
static bool         s_backlightOff         = false; // sleep timer
static bool         s_scheduleSleeping     = false; // schedule put backlight to sleep
static unsigned long s_schedGraceUntil     = 0;     // grace period after touch during schedule sleep
static int           s_ttCount             = 0;     // triple-tap reboot: consecutive content-area taps
static unsigned long s_ttLastMs            = 0;     // triple-tap reboot: timestamp of last counted tap
static unsigned long s_dtPendingMs         = 0;     // double-tap pause: deferred until the reboot window expires
static char          s_updateStr[24]  = "Never";

// Deep-sleep bookkeeping.  s_rtcSlept survives in RTC memory across the sleep
// so the next boot can tell a scheduled wake from a manual PWR OFF and skip the
// ten-endpoint prefetch.  Any touch wakes either kind, and a wake stays on like
// a normal boot — only a 2 s hold (or PWR OFF again) sends it back to sleep.
enum SleepReason : uint8_t {
    SLEEP_NONE      = 0,
    SLEEP_SCHEDULED = 1,
    SLEEP_POWER_OFF = 2,
};
RTC_DATA_ATTR static uint8_t s_rtcSlept = 0;

// Set for the whole boot that follows a PWR OFF tap-wake.  Arms the idle return
// to sleep and the hold-anywhere bail-out.
static bool          s_pwrOffWake    = false;
// The finger that woke the device must not register as a tap on the UI that
// boots underneath it.
static bool          s_swallowTouch  = false;
static unsigned long s_touchHeldSince = 0;

// Tap-wake housekeeping (PWR OFF only).
#define PWR_SLEEP_HOLD_MS   2000      // hold anywhere → straight back to sleep

// ILI9341 sleep-in.  TFT_SLPIN is only defined for some drivers in TFT_eSPI,
// and the panel is an ILI9341 on both CYD variants.
#define PANEL_SLPIN 0x10

// ── Panel / backlight sleep ───────────────────────────────────────────────
// The sleep timer used to blank only the PWM.  Blanking the panel too saves
// its ~10-20 mA and keeps GRAM intact, so a wake needs no full re-init.
static void backlightSleep() {
    if (s_backlightOff) return;
    s_backlightOff = true;
    tft.writecommand(TFT_DISPOFF);
    brightnessOff();
}

static void backlightWake() {
    if (!s_backlightOff) return;
    s_backlightOff = false;
    tft.writecommand(TFT_DISPON);
    brightnessRestore();
    delay(5);                 // display-on settle before the next redraw
    s_needsRedraw = true;     // the clock may have advanced while dark
}

// Blank the panel and put its driver into sleep-in.  DISPOFF alone only stops
// the scan-out; sleep-in is what drops the panel's own draw for the whole
// sleep.  tft.init() in setup() wakes it on the next boot, so nothing needs to
// happen on the way back up.
static void panelSleepIn() {
    tft.writecommand(TFT_DISPOFF);
    tft.writecommand(PANEL_SLPIN);
    delay(5);
}

// The touch IRQ (T_IRQ) is open drain, and ESP-IDF's EXT0 setup only enables the
// RTC input — it does not enable a pull-up.  Without one the line floats, so the
// wake is either dead or self-triggering.  The internal RTC pull-up costs a few
// µA and holds the line high until a finger pulls it down.
static void touchIrqPullUp() {
    rtc_gpio_init((gpio_num_t)TOUCH_IRQ);
    rtc_gpio_set_direction((gpio_num_t)TOUCH_IRQ, RTC_GPIO_MODE_INPUT_ONLY);
    rtc_gpio_pullup_en((gpio_num_t)TOUCH_IRQ);
    rtc_gpio_pulldown_dis((gpio_num_t)TOUCH_IRQ);
}

// Arm the wake source and stop.  Does not return.
static void armDeepSleep(uint8_t reason, uint32_t timerSecs) {
    Serial.printf("[SLEEP] %s — %s\n",
                  reason == SLEEP_POWER_OFF ? "PWR OFF" : "scheduled",
                  timerSecs ? "timer + touch wake" : "touch wake");
    Serial.flush();
    brightnessShutdownForSleep();   // BL held low for the whole deep sleep
    touchIrqPullUp();
    s_rtcSlept = reason;
    if (timerSecs) esp_sleep_enable_timer_wakeup((uint64_t)timerSecs * 1000000ULL);
    esp_sleep_enable_ext0_wakeup((gpio_num_t)TOUCH_IRQ, 0);   // tap wakes it
    esp_deep_sleep_start();                                   // does not return
}

// Full shut-down path: panel and backlight off first, then sleep.
static void enterDeepSleep(uint8_t reason, uint32_t timerSecs) {
    panelSleepIn();
    armDeepSleep(reason, timerSecs);
}

// Sleep until the schedule's wake hour instead of idling with WiFi, the panel
// and the CPU awake for the whole window.  Deep sleep draws a few microamps;
// the old backlight-only sleep still burned ~150-190 mA for hours.
static void enterScheduledSleep(int wakeHr) {
    time_t now = time(nullptr);
    struct tm tmv;
    localtime_r(&now, &tmv);
    tmv.tm_hour = wakeHr;
    tmv.tm_min  = 0;
    tmv.tm_sec  = 0;
    time_t target = mktime(&tmv);
    if (target <= now) target += 86400;
    uint64_t secs = (uint64_t)(target - now);
    if (secs < 60) secs = 60;   // never sleep/wake-loop on clock granularity

    Serial.printf("[SLEEP] scheduled wake at %02d:00 (%llu s)\n",
                  wakeHr, (unsigned long long)secs);
    Serial.flush();
    enterDeepSleep(SLEEP_SCHEDULED, (uint32_t)secs);
}
enum RefreshBit : uint16_t {
    REFRESH_FIRES     = 1 << 0,
    REFRESH_USGS      = 1 << 1,
    REFRESH_NEWS      = 1 << 2,
    REFRESH_VOLCANOES = 1 << 3,
    REFRESH_SOLAR     = 1 << 4,
    REFRESH_OUTAGES   = 1 << 5,
    REFRESH_EWS       = 1 << 6,
    REFRESH_MAPQ      = 1 << 7,
    REFRESH_MAPGRID   = 1 << 8,
    REFRESH_MAPSTORM  = 1 << 9,
    REFRESH_ALL_DATA  = 0xFFFF
};
static uint16_t s_refreshQueue = 0;
static bool    s_refreshAllWeather = false;

// ── RGB LED ───────────────────────────────────────────────────────────────
static void ledSet(bool r, bool g, bool b) {
    digitalWrite(LED_R, r ? LOW : HIGH);
    digitalWrite(LED_G, g ? LOW : HIGH);
    digitalWrite(LED_B, b ? LOW : HIGH);
}

// ── Async fetch worker (Core 0) ────────────────────────────────────────────
enum FetchCmd : uint8_t {
    FETCH_NONE = 0,
    FETCH_WEATHER,
    FETCH_WEATHER_LOC,
    FETCH_BOOT_BG,    // pre-fetch all data screens at boot
    FETCH_FIRES,
    FETCH_USGS,
    FETCH_OUTAGES,
    FETCH_VOLCANOES,
    FETCH_SOLAR,
    FETCH_NEWS,
    FETCH_EWS,
    FETCH_MAPQ,
    FETCH_MAPGRID,
    FETCH_MAPSTORM,
    FETCH_WXMAP
};

static TaskHandle_t      s_fetchTask    = nullptr;
static SemaphoreHandle_t s_dataMutex    = nullptr;
static volatile FetchCmd s_fetchCmd     = FETCH_NONE;
static volatile bool     s_fetchDone    = false;
static volatile bool     s_fetchOk      = false;

// Per-screen completion (worker writes, main loop reads+clears)
static volatile bool s_firesDone = false, s_firesOk = false;
static volatile bool s_usgsDone  = false, s_usgsOk  = false;
static volatile bool s_mapQDone  = false, s_mapQOk  = false;
static volatile bool s_mapGDone  = false, s_mapGOk  = false;
static volatile bool s_mapSDone  = false, s_mapSOk  = false;
static volatile bool s_wxMapDone = false, s_wxMapOk = false;
static volatile bool s_solarDone = false;
static volatile bool s_volcanoesDone = false, s_volcanoesOk = false;
static volatile bool s_outagesDone = false, s_outagesOk = false;
static volatile bool s_ewsDone = false, s_ewsOk = false;
static volatile bool s_newsDone = false, s_newsOk = false;

static void fetchWorker(void *param) {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        FetchCmd cmd = s_fetchCmd;

        switch (cmd) {
            case FETCH_WEATHER: {
                bool ok = weatherFetch(g_location.lat, g_location.lon);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                if (ok) {
                    char t[10]; timeGetShort(t);
                    snprintf(s_updateStr, sizeof(s_updateStr), "Updated %s", t);
                    if (timeIsValid()) { time_t t = time(nullptr); s_lastWeatherHour = localtime(&t)->tm_hour; }
                }
                s_fetchOk = ok;
                s_fetchDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_WEATHER_LOC:
                locationFetch();
                {
                    bool ok = weatherFetch(g_location.lat, g_location.lon);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    if (ok) {
                        char t[10]; timeGetShort(t);
                        snprintf(s_updateStr, sizeof(s_updateStr), "Updated %s", t);
                        if (timeIsValid()) { time_t tnow = time(nullptr); s_lastWeatherHour = localtime(&tnow)->tm_hour; }
                    }
                    s_fetchOk = ok;
                    s_fetchDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                break;
            case FETCH_BOOT_BG:
                // Weather first (worker task = WiFiClientSecure works)
                {
                    bool ok = weatherFetch(g_location.lat, g_location.lon);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    if (ok) {
                        char t[10]; timeGetShort(t);
                        snprintf(s_updateStr, sizeof(s_updateStr), "Updated %s", t);
                        if (timeIsValid()) { time_t tnow = time(nullptr); s_lastWeatherHour = localtime(&tnow)->tm_hour; }
                    }
                    s_fetchOk = ok;
                    s_fetchDone = true;
                    xSemaphoreGive(s_dataMutex);
                }

                // The link can drop and re-associate during the first TLS call
                // (seen as status 3 -> 5 -> 3). Fetches that guard on
                // WiFi.isConnected() would bail out instantly and leave their
                // screens stuck on "Fetching..." until visited again, so wait
                // for the link to settle before the prefetch.
                for (int i = 0; i < 150 && WiFi.status() != WL_CONNECTED; i++) delay(100);
                delay(1000);

                g_firesPending     = true;
                g_usgsPending      = true;
                g_outagesPending   = true;
                g_solarPending     = true;
                g_newsPending      = true;
                g_volcanoesPending = true;
                g_ewsPending      = true;
                g_mapQuakesPending = true;
                g_mapGridPending   = true;
                g_mapStormsPending = true;
                g_wxMapPending     = true;

                {
                    bool ok = firesFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_firesOk = ok;
                    s_firesDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = usgsFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_usgsOk = ok;
                    s_usgsDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    // CONUS quake layer — prefetched so opening MAP is instant.
                    bool ok = mapQuakesFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_mapQOk = ok;
                    s_mapQDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = mapGridFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_mapGOk = ok;
                    s_mapGDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = mapStormsFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_mapSOk = ok;
                    s_mapSDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = outagesFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_outagesOk = ok;
                    s_outagesDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    solarFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_solarDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = newsFetch(s_wifiOk, g_location.city);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_newsOk = ok;
                    s_newsDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = volcanoesFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_volcanoesOk = ok;
                    s_volcanoesDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = ewsFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_ewsOk = ok;
                    s_ewsDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                {
                    bool ok = wxMapFetch(s_wifiOk);
                    xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                    s_wxMapOk = ok;
                    s_wxMapDone = true;
                    xSemaphoreGive(s_dataMutex);
                }
                break;

            case FETCH_FIRES: {
                bool ok = firesFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_firesOk = ok;
                s_firesDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_USGS: {
                bool ok = usgsFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_usgsOk = ok;
                s_usgsDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_MAPQ: {
                bool ok = mapQuakesFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_mapQOk = ok;
                s_mapQDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_MAPGRID: {
                bool ok = mapGridFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_mapGOk = ok;
                s_mapGDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_MAPSTORM: {
                bool ok = mapStormsFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_mapSOk = ok;
                s_mapSDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_WXMAP: {
                bool ok = wxMapFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_wxMapOk = ok;
                s_wxMapDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_OUTAGES: {
                bool ok = outagesFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_outagesOk = ok;
                s_outagesDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_SOLAR:
                solarFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_solarDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            case FETCH_VOLCANOES: {
                bool ok = volcanoesFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_volcanoesOk = ok;
                s_volcanoesDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_NEWS: {
                bool ok = newsFetch(s_wifiOk, g_location.city);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_newsOk = ok;
                s_newsDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            case FETCH_EWS: {
                bool ok = ewsFetch(s_wifiOk);
                xSemaphoreTake(s_dataMutex, portMAX_DELAY);
                s_ewsOk = ok;
                s_ewsDone = true;
                xSemaphoreGive(s_dataMutex);
                break;
            }
            default:
                break;
        }

        s_fetchCmd = FETCH_NONE;
        ledSet(false, false, false);
    }
}

static bool workerBusy() { return s_fetchCmd != FETCH_NONE; }

// Weather trigger (hourly — called from loop)
static void triggerFetch(bool includeLocation) {
    if (!s_fetchTask || workerBusy()) return;
    s_fetchDone = false;
    s_fetchCmd  = includeLocation ? FETCH_WEATHER_LOC : FETCH_WEATHER;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
}

// Screen triggers (called from screen draw functions — must be non-static)
bool triggerFiresFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_firesPending = true;
    s_firesDone = false;
    s_fetchCmd  = FETCH_FIRES;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerUsgsFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_usgsPending = true;
    s_usgsDone = false;
    s_fetchCmd  = FETCH_USGS;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerMapQuakesFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_mapQuakesPending = true;
    s_mapQDone = false;
    s_fetchCmd = FETCH_MAPQ;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerMapGridFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_mapGridPending = true;
    s_mapGDone = false;
    s_fetchCmd = FETCH_MAPGRID;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerMapStormsFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_mapStormsPending = true;
    s_mapSDone = false;
    s_fetchCmd = FETCH_MAPSTORM;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerWxMapFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_wxMapPending = true;
    s_wxMapDone = false;
    s_fetchCmd = FETCH_WXMAP;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerOutagesFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_outagesPending = true;
    s_outagesDone = false;
    s_fetchCmd  = FETCH_OUTAGES;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerSolarFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_solarPending = true;
    s_solarDone = false;
    s_fetchCmd  = FETCH_SOLAR;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerNewsFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_newsPending = true;
    s_newsDone = false;
    s_fetchCmd  = FETCH_NEWS;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerVolcanoesFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_volcanoesPending = true;
    s_volcanoesDone = false;
    s_fetchCmd  = FETCH_VOLCANOES;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

bool triggerEwsFetch() {
    if (!s_fetchTask || workerBusy()) return false;
    g_ewsPending = true;
    s_ewsDone = false;
    s_fetchCmd  = FETCH_EWS;
    ledSet(false, false, true);
    xTaskNotifyGive(s_fetchTask);
    return true;
}

// Weather refresh trigger — called from weather screen draw functions when
// data is older than WEATHER_STALE_SECS.  Sets the flag for the main loop
// to dispatch on the next iteration (60 s cooldown enforced there).
bool triggerWeatherRefresh() {
    if (!s_fetchTask || workerBusy()) return false;
    s_refreshAllWeather = true;
    return true;
}

// ── Splash art — quantum smoke / orbital design ───────────────────────────
static void drawSplashArt(TFT_eSPI &tft) {
    const int cx = 160, cy = 60;

    // 12 dim radiating spokes
    for (int i = 0; i < 12; i++) {
        float a  = i * M_PI / 6.0f;
        int   x1 = cx + (int)(14 * cosf(a));
        int   y1 = cy + (int)(14 * sinf(a));
        int   x2 = cx + (int)(52 * cosf(a));
        int   y2 = cy + (int)(52 * sinf(a));
        if (y2 > 108) y2 = 108;
        tft.drawLine(x1, y1, x2, y2, COL_DIM);
    }

    // Concentric rings: dim inner, themed outer
    tft.drawCircle(cx, cy, 14, COL_DIM);
    tft.drawCircle(cx, cy, 28, COL_DIM);
    tft.drawCircle(cx, cy, 44, g_themeColor);

    // 6 themed accent rays between main spokes
    for (int i = 0; i < 6; i++) {
        float a  = i * M_PI / 3.0f + M_PI / 12.0f;
        int   x1 = cx + (int)(28 * cosf(a));
        int   y1 = cy + (int)(28 * sinf(a));
        int   x2 = cx + (int)(44 * cosf(a));
        int   y2 = cy + (int)(44 * sinf(a));
        if (y2 > 108) y2 = 108;
        tft.drawLine(x1, y1, x2, y2, g_themeColor);
    }

    // Outer particles at r=48-58, clipped to art area
    for (int i = 0; i < 18; i++) {
        float a  = i * M_PI / 9.0f;
        float r  = 48.0f + (i % 3) * 5.0f;
        int   px = cx + (int)(r * cosf(a));
        int   py = cy + (int)(r * sinf(a));
        if (py > 108) continue;
        tft.fillCircle(px, py, 1, (i % 3 == 0) ? g_themeColor : COL_DIM);
    }

    // Inner nebula scatter dots
    static const int8_t nebX[] = { -8,  6, -12, 10, -5,  9, -4,  7 };
    static const int8_t nebY[] = { -10, -8,   3,  6, 15, -15, -20, 18 };
    for (int i = 0; i < 8; i++)
        tft.fillCircle(cx + nebX[i], cy + nebY[i], 1, COL_DIM);

    // Center glow
    tft.fillCircle(cx, cy, 7, g_themeColor);
    tft.fillCircle(cx, cy, 3, COL_WHITE);
}

// ── Splash screen ─────────────────────────────────────────────────────────
// Takes a target so the capture build can redraw the splash into its sprite.
static void showSplashTo(TFT_eSPI &g, const char *msg) {
    g.fillScreen(COL_BG);
    drawSplashArt(g);

    int tw;

    signBegin(g, SIGN_MD);
    g.setTextColor(g_themeColor, COL_BG);
    tw = g.textWidth("xXMayDayXx");
    g.setCursor((SCREEN_W - tw) / 2, 116);
    g.print("xXMayDayXx");
    signEnd(g);

    signBegin(g, SIGN_BAR);
    g.setTextColor(COL_WHITE, COL_BG);
    tw = g.textWidth("xXCYD-Weather-StationXx");
    g.setCursor((SCREEN_W - tw) / 2, 150);
    g.print("xXCYD-Weather-StationXx");

    g.setTextColor(g_themeColor, COL_BG);
    tw = g.textWidth("xXQuantum-SmokeXx");
    g.setCursor((SCREEN_W - tw) / 2, 178);
    g.print("xXQuantum-SmokeXx");
    signEnd(g);

    if (msg && msg[0]) {
        signBegin(g, SIGN_SM);
        g.setTextColor(g_themeColor, COL_BG);
        tw = g.textWidth(msg);
        g.setCursor((SCREEN_W - tw) / 2, 208);
        g.print(msg);
        signEnd(g);
    }
}

static void showSplash(const char *msg) { showSplashTo(tft, msg); }

// ── WiFi ──────────────────────────────────────────────────────────────────
static void connectWifi() {
    showSplash("Connecting to WiFi...");
    char ssid[64], pass[64];
    wifiGetSSID(ssid, sizeof(ssid));
    wifiGetPass(pass, sizeof(pass));
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, pass);
    unsigned long t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 12000) delay(100);
    // Modem sleep stalls multi-record TLS downloads: the USGS quake list (28 KB)
    // reads one record then times out.  The display is mains/USB powered.
    WiFi.setSleep(false);
    s_wifiOk = (WiFi.status() == WL_CONNECTED);
    if (!s_wifiOk) showSplash("WiFi failed!");
}

// ── Weather fetch (sync — used only during boot before worker task starts) ──
static void ensureLocation() {
    if (!s_wifiOk) return;
    if (!g_location.valid) {
        g_location.lat       = 39.8283f;
        g_location.lon       = -98.5795f;
        g_location.utcOffset = -18000;
        g_location.valid     = true;
        strncpy(g_location.city,   "Kansas City", sizeof(g_location.city) - 1);
        strncpy(g_location.region, "Missouri",    sizeof(g_location.region) - 1);
        strncpy(g_location.tz,     "America/Chicago", sizeof(g_location.tz) - 1);
    }
}

// Screens: 0=Now, 1=Hourly, 2=5-Day, 3=Solar, 4=Alerts, 5=AEWS, 6=Fires, 7=USGS, 8=Outages, 9=Volcanoes, 10=News, 11=Planner, 12=Map, 13=WX Map, 14=Settings
static void gotoScreen(int n) {
    // Wrap around: 14→0 forward, 0→14 backward
    s_screen         = (n % 15 + 15) % 15;
    s_lastAutoRotate = millis();
    s_needsRedraw    = true;
    s_ttCount        = 0;   // a screen change breaks any triple-tap sequence
}

static void redrawTo(TFT_eSPI &target) {
    switch (s_screen) {
        case 0: screenCurrentDraw(target, s_wifiOk);  break;
        case 1: screenHourlyDraw(target, s_wifiOk);   break;
        case 2: screenForecastDraw(target, s_wifiOk); break;
        case 3: screenSolarDraw(target, s_wifiOk);    break;
        case 4: screenFireteamDraw(target, s_wifiOk); break;
        case 5: screenEwsDraw(target, s_wifiOk);      break;
        case 6: screenFiresDraw(target, s_wifiOk);    break;
        case 7: screenUsgsDraw(target, s_wifiOk);     break;
        case 8: screenOutagesDraw(target, s_wifiOk);  break;
        case 9: screenVolcanoesDraw(target, s_wifiOk); break;
        case 10: screenNewsDraw(target, s_wifiOk);    break;
        case 11: screenPlannerDraw(target, s_wifiOk);  break;
        case 12: screenMapDraw(target, s_wifiOk);      break;
        case 13: screenMap2Draw(target, s_wifiOk);     break;
        case 14: screenSettingsDraw(target, s_wifiOk); break;
    }
}

static void redraw() {
    // One SPI transaction for the whole frame. Without this every primitive is
    // its own transaction with CS flapping in between, which both slows the
    // frame down and exposes the clear-then-draw pass on a page change.
    tft.startWrite();
    redrawTo(tft);
    tft.endWrite();
    s_needsRedraw = false;
}

// ── First-boot rotation calibration (2USB only) ──────────────────────────────
// Some 2USB panels are physically rotated — tap to cycle rotation, hold 2s to confirm.
// Runs once; persisted via NVS key "rot_cal". Only for CYD_USB_VERSION == 2.

static int  s_rotation = 1;   // default landscape, overridden by NVS or calibration

// ── ILI9341 MADCTL configuration for 2USB landscape displays ──────────────
// Different CYD boards mount the LCD glass in different orientations.  We
// combine two bits to cover all variants:
//   MV (bit 5): row/column swap — fixes 90° rotation on portrait-native glass
//   MY (bit 7): Y-axis mirror — fixes upside-down display
// Four combos cycle via calibration; the chosen value is stored in NVS.
static uint8_t s_madctl = 0x80;   // NVS-backed MADCTL value

static void applyRotation() {
#if CYD_USB_VERSION == 2
    tft.setRotation(1);                              // landscape dimensions
    tft.writecommand(TFT_MADCTL);                    // override MADCTL set by setRotation
    tft.writedata(s_madctl);
#else
    tft.setRotation(s_rotation);
#endif
}

// Build the MADCTL value for a given combo index (0-3).
// 0: MV=1, MY=0 → 0x28 (swap, no mirror  — portrait glass)
// 1: MV=1, MY=1 → 0xA8 (swap + mirror)
// 2: MV=0, MY=0 → 0x00 (no swap, no mirror — landscape glass)
// 3: MV=0, MY=1 → 0x80 (no swap, mirror   — landscape glass flipped)
static uint8_t madctlForCombo(int idx) {
    switch (idx & 3) {
        case 0:  return TFT_MAD_MV | TFT_MAD_BGR;           // 0x28
        case 1:  return TFT_MAD_MV | TFT_MAD_MY | TFT_MAD_BGR; // 0xA8
        case 2:  return 0x00;                               // 0x00
        default: return TFT_MAD_MY;                          // 0x80
    }
}

// ── Calibration version ─────────────────────────────────────────────────────
// Single versioned key replaces the old individual-key approach.  If cal_ver
// isn't CURRENT_CAL_VER (e.g. after an upgrade or fresh flash), all calibration
// screens re-run.  This avoids the v1.1.8 bug where individual keys were
// silently filled by the upgrade-path code, suppressing the actual screens.
#define CURRENT_CAL_VER  2

// ── First-boot display calibration (2USB only) ────────────────────────────
// Cycles through the 4 MADCTL combinations so the user can find the correct
// one.  Shows a large asymmetric pattern that makes the orientation obvious.
// Serial M cycles MADCTL combos; T cycles touch rotation.
static void displayCalibrate() {
#if CYD_USB_VERSION == 2
    if (nvsGetInt("cal_ver", -1) >= CURRENT_CAL_VER) {
        s_madctl = (uint8_t)nvsGetInt("madctl", 0x80);
        return;
    }

    s_madctl = madctlForCombo(0);  // start at combo 0
    digitalWrite(TFT_BL, HIGH);

    auto drawDisplayCal = [&]() {
        tft.fillScreen(COL_BG);
        applyRotation();
        tft.fillScreen(COL_BG);

        // ── Distinctive corner markers ──
        // Top-left: amber filled triangle pointing down-right
        tft.fillTriangle(2, 2, 60, 2, 2, 60, COL_AMBER);
        tft.fillTriangle(4, 4, 56, 4, 4, 56, COL_BG);
        tft.fillTriangle(2, 2, 60, 2, 2, 60, COL_AMBER);

        // Top-right: colored "L" bracket
        tft.fillRect(SCREEN_W - 50, 2, 48, 8, g_themeColor);
        tft.fillRect(SCREEN_W - 8, 2, 6, 48, g_themeColor);

        // Bottom-left: amber ring
        tft.fillCircle(24, SCREEN_H - 24, 20, COL_AMBER);
        tft.fillCircle(24, SCREEN_H - 24, 16, COL_BG);
        tft.fillCircle(24, SCREEN_H - 24, 20, COL_AMBER);

        // Bottom-right: crosshair + circle
        tft.drawLine(SCREEN_W - 40, SCREEN_H - 24, SCREEN_W - 8, SCREEN_H - 24, g_themeColor);
        tft.drawLine(SCREEN_W - 24, SCREEN_H - 40, SCREEN_W - 24, SCREEN_H - 8, g_themeColor);
        tft.drawCircle(SCREEN_W - 24, SCREEN_H - 24, 14, g_themeColor);

        // Center: "T" orientation letter
        tft.fillRect(SCREEN_W / 2 - 16, SCREEN_H / 2 - 24, 32, 6, COL_WHITE);
        tft.fillRect(SCREEN_W / 2 - 4, SCREEN_H / 2 - 24, 8, 48, COL_WHITE);

        // ── Combo number and description ──
        int idx;
        if      (s_madctl == (TFT_MAD_MV | TFT_MAD_BGR))             idx = 0;
        else if (s_madctl == (TFT_MAD_MV | TFT_MAD_MY | TFT_MAD_BGR)) idx = 1;
        else if (s_madctl == 0x00)                                    idx = 2;
        else                                                          idx = 3;

        tft.setTextFont(FONT_LG);
        tft.setTextColor(g_themeColor, COL_BG);
        char buf[16]; snprintf(buf, sizeof(buf), "MODE %d", idx);
        int tw = tft.textWidth(buf);
        tft.setCursor((SCREEN_W - tw) / 2, 68);
        tft.print(buf);

        // Tap instruction
        tft.setTextFont(FONT_MD);
        tft.setTextColor(COL_WHITE, COL_BG);
        const char *msg = "Tap to change";
        tw = tft.textWidth(msg);
        tft.setCursor((SCREEN_W - tw) / 2, SCREEN_H - 72);
        tft.print(msg);

        // Hold instruction
        tft.setTextFont(FONT_SM);
        tft.setTextColor(COL_DIM, COL_BG);
        msg = "Hold 2s to confirm";
        tw = tft.textWidth(msg);
        tft.setCursor((SCREEN_W - tw) / 2, SCREEN_H - 52);
        tft.print(msg);
    };

    drawDisplayCal();

    {
        unsigned long holdStart = 0;
        bool wasTouched = false;
        int  curCombo = 0;

        while (true) {
            bool nowTouched = touchIsHeld();

            if (nowTouched && !wasTouched) {
                holdStart = millis();
            } else if (!nowTouched && wasTouched && holdStart > 0) {
                if (millis() - holdStart < 1200) {
                    curCombo = (curCombo + 1) & 3;
                    s_madctl = madctlForCombo(curCombo);
                    drawDisplayCal();
                }
            }

            if (nowTouched && wasTouched && holdStart > 0) {
                if (millis() - holdStart >= 2000) break;
            }

            wasTouched = nowTouched;
            delay(30);
        }

        while (touchIsHeld()) { delay(30); }
        delay(200);
    }

    nvsPutInt("madctl", s_madctl);
    // cal_ver is written by touchCalibrate() below
#endif
}

// ── First-boot touch calibration ─────────────────────────────────────────────
// 2USB boards ship with digitizers in one of four orientations. This cycles
// through all four XPT2046 rotations (0-3) so the user can find the one where
// the touch cursor follows their finger correctly.
// Tap to cycle; hold 2s to confirm. Runs once (cal_ver guard shared with
// rotation/mirror).  Serial 'T' and Settings → Touch Flip re-trigger.
static void touchCalibrate() {
#if CYD_USB_VERSION == 2
    if (nvsGetInt("cal_ver", -1) >= CURRENT_CAL_VER) return;

    digitalWrite(TFT_BL, HIGH);

    // ── Draw static background (rotation number, instructions, corner targets) ──
    auto drawStatic = []() {
        tft.fillScreen(COL_BG);

        // Rotation number dead center
        tft.setTextFont(FONT_LG);
        tft.setTextColor(g_themeColor, COL_BG);
        char buf[4]; snprintf(buf, sizeof(buf), "%d", touchGetRotation());
        int tw = tft.textWidth(buf);
        tft.setCursor((SCREEN_W - tw) / 2, SCREEN_H / 2 - 40);
        tft.print(buf);

        // Primary instruction
        tft.setTextFont(FONT_MD);
        tft.setTextColor(COL_WHITE, COL_BG);
        const char *msg = "Tap to cycle touch";
        tw = tft.textWidth(msg);
        tft.setCursor((SCREEN_W - tw) / 2, SCREEN_H / 2);
        tft.print(msg);

        // Secondary instruction
        tft.setTextFont(FONT_SM);
        tft.setTextColor(COL_DIM, COL_BG);
        msg = "Hold 2s to confirm";
        tw = tft.textWidth(msg);
        tft.setCursor((SCREEN_W - tw) / 2, SCREEN_H / 2 + 30);
        tft.print(msg);

        // Four corner crosshair targets — touch each to verify cursor alignment
        const int CX = 14, CY = 14, CS = 18;
        uint16_t tc = COL_DIM;
        tft.drawRect(CX, CY, CS, CS, tc);
        tft.drawLine(CX, CY, CX + CS, CY + CS, tc);
        tft.drawLine(CX, CY + CS, CX + CS, CY, tc);

        tft.drawRect(SCREEN_W - CX - CS, CY, CS, CS, tc);
        tft.drawLine(SCREEN_W - CX - CS, CY, SCREEN_W - CX, CY + CS, tc);
        tft.drawLine(SCREEN_W - CX - CS, CY + CS, SCREEN_W - CX, CY, tc);

        tft.drawRect(CX, SCREEN_H - CY - CS, CS, CS, tc);
        tft.drawLine(CX, SCREEN_H - CY, CX + CS, SCREEN_H - CY - CS, tc);
        tft.drawLine(CX, SCREEN_H - CY - CS, CX + CS, SCREEN_H - CY, tc);

        tft.drawRect(SCREEN_W - CX - CS, SCREEN_H - CY - CS, CS, CS, tc);
        tft.drawLine(SCREEN_W - CX, SCREEN_H - CY, SCREEN_W - CX - CS, SCREEN_H - CY - CS, tc);
        tft.drawLine(SCREEN_W - CX - CS, SCREEN_H - CY, SCREEN_W - CX, SCREEN_H - CY - CS, tc);
    };

    drawStatic();

    unsigned long holdStart = 0;
    bool wasTouched = false;
    int  curX = -1, curY = -1;
    int  lastX = -1, lastY = -1;
    bool dirty = false;

    while (true) {
        int16_t tx, ty;
        bool nowTouched = touchIsHeld(&tx, &ty);

        if (nowTouched) {
            curX = tx; curY = ty;
        }

        // ── Touch-down ──
        if (nowTouched && !wasTouched) {
            holdStart = millis();
            lastX = curX; lastY = curY;
            dirty = true;                // draw cursor
        }
        // ── Released ──
        else if (!nowTouched && wasTouched && holdStart > 0) {
            if (millis() - holdStart < 1200) {
                touchSetRotation((touchGetRotation() + 1) % 4);
                drawStatic();
                // Re-draw cursor if finger is back down (edge: retap within one frame)
            }
            // Erase cursor
            tft.fillCircle(lastX, lastY, 7, COL_BG);
            lastX = lastY = -1;
            dirty = false;
        }
        // ── Hold-to-confirm ──
        else if (nowTouched && wasTouched && holdStart > 0) {
            if (millis() - holdStart >= 2000) {
                // Erase cursor before we leave
                if (lastX >= 0) tft.fillCircle(lastX, lastY, 7, COL_BG);
                break;
            }
        }

        // ── Update cursor position ──
        if (nowTouched && dirty && (curX != lastX || curY != lastY)) {
            // Erase old position
            if (lastX >= 0) tft.fillCircle(lastX, lastY, 7, COL_BG);
            // Draw new position
            tft.fillCircle(curX, curY, 6, COL_AMBER);
            tft.drawCircle(curX, curY, 6, COL_WHITE);
            lastX = curX; lastY = curY;
        }

        wasTouched = nowTouched;
        delay(30);
    }

    // Wait for finger to lift
    while (touchIsHeld()) { delay(30); }
    delay(200);

    nvsPutInt("cal_ver", CURRENT_CAL_VER);  // marks ALL calibrations complete
    nvsPutInt("touch_cal", 1);              // keep old key for backwards compat
#endif
}

// PWR OFF wake.  Any touch on the panel wakes the chip (EXT0 on T_IRQ), and
// once awake it is a normal boot on the fast path: it stays on until PWR OFF is
// tapped again or the 2 s hold-to-sleep gesture in loop() is used.  No timed
// auto-off — that would make a waking tap behave like the scheduled sleep.
// ─────────────────────────────────────────────────────────────────────────
void setup() {
    Serial.begin(115200);

    // brightnessShutdownForSleep() latches the backlight pin low through deep
    // sleep (gpio_hold_en + gpio_deep_sleep_hold_en).  On ESP32 that hold
    // survives the wake until it is released, so without this the screen stays
    // dark after a touch wake even though the device boots and runs.
    gpio_hold_dis((gpio_num_t)TFT_BL);
    gpio_deep_sleep_hold_dis();

    // Kill the backlight before anything else can light it: after a wake the
    // pin floats until brightnessInit() runs, and the wake gate below has to
    // boot in the dark.
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, TFT_BACKLIGHT_ON ? LOW : HIGH);

    // SLEEP_NONE (normal boot), SLEEP_SCHEDULED or SLEEP_POWER_OFF as written
    // by armDeepSleep().  Read and clear it immediately so a later ordinary
    // boot cannot inherit the flag.
    uint8_t sleepReason = s_rtcSlept;
    s_rtcSlept = 0;
    esp_sleep_wakeup_cause_t wakeCause = esp_sleep_get_wakeup_cause();
    bool wokeFromSleep = (sleepReason != SLEEP_NONE) &&
                         (wakeCause != ESP_SLEEP_WAKEUP_UNDEFINED);

    if (wakeCause == ESP_SLEEP_WAKEUP_EXT0) {
        // The waking pad is still configured as an RTC IO.  Re-enable the
        // pull-up before it is used again.
        touchIrqPullUp();
        s_swallowTouch = true;   // the waking finger is not a UI tap
    }
    s_pwrOffWake = wokeFromSleep && sleepReason == SLEEP_POWER_OFF;

    pinMode(LED_R, OUTPUT); pinMode(LED_G, OUTPUT); pinMode(LED_B, OUTPUT);
    ledSet(false, false, false);

    nvsInit();
    wifiConfigLoad();   // reads wifi.txt from SD if present, saves to NVS
    themeColorInit();

    // TFT_eSPI init
    tft.init();

    // ── Display rotation ─────────────────────────────────────────────────
    // ESP32-32E (1-USB): standard landscape → rotation 1
    // 2-USB:              NVS-backed rotation (calibrated on first boot)
    applyRotation();

    tft.fillScreen(COL_BG);
    brightnessInit();

    // Touch on VSPI (separate from TFT_eSPI's HSPI bus)
    touchInit();

    // First-boot calibrations — only on 2USB, only once each
    displayCalibrate();
    applyRotation();   // re-apply in case calibration changed it
    touchCalibrate();

    showSplash(wokeFromSleep ? "Waking up..." : "Starting up...");
    ledSet(false, true, false);

    connectWifi();
    s_wifiOk = (WiFi.status() == WL_CONNECTED);

#if CAPTURE_SPRITE
    // Screenshot build only. 320×240×8bpp = 76,800 bytes; by the time the boot
    // fetches and TLS contexts have run, the largest free block is ~65 KB, so
    // this must be allocated now. Not in release builds — it costs 76.8 KB.
    s_capSpr = new TFT_eSprite(&tft);
    s_capSpr->setColorDepth(8);
    s_capReady = s_capSpr->createSprite(SCREEN_W, SCREEN_H) != nullptr;
    Serial.printf("[CAP] sprite=%d heap=%u max=%u\n",
                  s_capReady, ESP.getFreeHeap(), ESP.getMaxAllocHeap());
#endif

    s_dataMutex = xSemaphoreCreateMutex();

    if (s_wifiOk) {
        showSplash("Getting location...");
        locationLoad();
        if (!g_location.valid) locationFetch();

        showSplash("Syncing time...");
        timeSyncInit(g_location.valid ? g_location.utcOffset : 0);
        for (int i = 0; i < 30 && !timeIsValid(); i++) delay(100);   // 3 s max

        ensureLocation();
        screenshotInit(tft, redrawTo);
    }

    // Launch async fetch worker on Core 0
    xTaskCreatePinnedToCore(fetchWorker, "fetch", 24576, nullptr, 1, &s_fetchTask, 0);

    // A deep-sleep wake has no weather in RAM (statics reset across deep sleep)
    // and the NOW screen only asks for a refresh once it has a timestamp, so
    // kick the first fetch here instead of waiting for the hour scheduler.
    if (s_wifiOk && wokeFromSleep) {
        s_lastWeatherAttempt = millis();
        triggerFetch(false);
    }

    // Kick off background fetches — data screens + weather (worker task = TLS works)
    // Any wake from deep sleep (scheduled or PWR OFF) skips the ten-endpoint
    // prefetch: the active screen's stale() check fetches what it needs on its
    // first draw, keeping the wake short and cheap.
    if (wokeFromSleep) {
        Serial.printf("[SLEEP] woke from deep sleep (reason %u, cause %d), prefetch skipped\n",
                      (unsigned)sleepReason, (int)wakeCause);
    }
    if (s_wifiOk && !wokeFromSleep) {
        s_fetchCmd = FETCH_BOOT_BG;
        xTaskNotifyGive(s_fetchTask);

        showSplash("Fetching weather...");
        for (int i = 0; i < 160 && !s_fetchDone && s_wifiOk; i++) delay(50);  // 8 s

        if (s_wifiOk) showSplash("Fetching fires...");
        for (int i = 0; i < 60 && !s_firesDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching USGS...");
        for (int i = 0; i < 60 && !s_usgsDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching map...");
        for (int i = 0; i < 60 && !s_mapQDone && s_wifiOk; i++) delay(50);

        // Grid and storms ride along with the map prefetch; neither blocks
        // anything else, so they share one splash line.
        if (s_wifiOk) showSplash("Fetching map...");
        for (int i = 0; i < 60 && (!s_mapGDone || !s_mapSDone) && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching outages...");
        for (int i = 0; i < 60 && !s_outagesDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching solar...");
        for (int i = 0; i < 60 && !s_solarDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching news...");
        for (int i = 0; i < 60 && !s_newsDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching volcanoes...");
        for (int i = 0; i < 60 && !s_volcanoesDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching EWS...");
        for (int i = 0; i < 60 && !s_ewsDone && s_wifiOk; i++) delay(50);

        if (s_wifiOk) showSplash("Fetching weather map...");
        for (int i = 0; i < 80 && !s_wxMapDone && s_wifiOk; i++) delay(50);
    }

    ledSet(false, false, false);
    s_lastTouchMs = millis();      // prevent immediate sleep timer trigger
    // Give every boot a minute inside the schedule window before the device can
    // deep-sleep again — otherwise a manual boot at 10:30 PM would vanish
    // before the user could navigate, and a touch wake would do the same.
    s_schedGraceUntil = millis() + 60000UL;
    s_needsRedraw = true;
    Serial.println("READY");
}

// ─────────────────────────────────────────────────────────────────────────
void loop() {
    // Live WiFi state. s_wifiOk used to be sampled once during boot, so a drop
    // at that instant left every screen and guarded fetch reporting offline for
    // the whole session even though the link came back seconds later.
    static unsigned long lastWifiCheck = 0, lastWifiRetry = 0;
    if (millis() - lastWifiCheck > 2000) {
        lastWifiCheck = millis();
        bool connected = (WiFi.status() == WL_CONNECTED);
        if (connected != s_wifiOk) {
            s_wifiOk = connected;
            s_needsRedraw = true;
        }
        if (!connected && millis() - lastWifiRetry > 15000) {
            lastWifiRetry = millis();
            WiFi.reconnect();
        }
    }

    // Late-link recovery. setup() is the only place that fetches the location
    // and starts NTP, and it only does so if WiFi associated within its 12 s
    // window. When it does not, the device used to sit on "No weather data" for
    // ever: the NOW screen only asks for weather once it has a location and a
    // timestamp, and neither was ever fetched. Catch up once, when the link
    // appears — g_location.valid is the tell, because boot's ensureLocation()
    // always leaves it set.
    static bool s_lateWifiRecovered = false;
    if (s_wifiOk && !s_lateWifiRecovered) {
        s_lateWifiRecovered = true;
        if (!g_location.valid) {
            Serial.println("[WIFI] link came up after boot - catching up location/time");
            locationLoad();
            if (!g_location.valid) locationFetch();
            ensureLocation();
            timeSyncInit(g_location.valid ? g_location.utcOffset : 0);
            if (!workerBusy()) triggerFetch(true);
        }
    }

    // Brightness update (auto=LDR, fixed=no-op)
    static unsigned long lastLdr = 0;
    if (millis() - lastLdr > 5000) {
        if (!s_backlightOff) brightnessAutoUpdate();
        lastLdr = millis();
    }

    // WiFi health check — update status and attempt reconnect if link is down.
    // s_wifiOk was previously set once at boot and never updated, so a mid-run
    // disconnection would cause silent fetch failures forever.
    {
        static unsigned long s_lastWifiCheck = 0;
        if (millis() - s_lastWifiCheck > 30000) {
            wl_status_t st = WiFi.status();
            if (st != WL_CONNECTED && s_wifiOk) {
                // Connection dropped — try to bring it back
                WiFi.reconnect();
            }
            s_wifiOk = (st == WL_CONNECTED);
            s_lastWifiCheck = millis();
        }
    }

    // Heap watchdog — log free heap every 5 min to track fragmentation
    {
        static unsigned long s_lastHeapLog = 0;
        if (millis() - s_lastHeapLog > 300000) {
            Serial.printf("[HEAP] free:%u maxBlock:%u\n",
                          ESP.getFreeHeap(), ESP.getMaxAllocHeap());
            s_lastHeapLog = millis();
        }
    }

    // 5-hour periodic restart — prevents heap fragmentation from
    // JsonDocument reallocs accumulating over long uptimes.
    // Only restarts when the Core 0 worker is idle (no fetch in flight).
    // Left ungated on the backlight: deferring it past a long dark spell would
    // make the first touch after that spell reboot instead of showing a page.
    if (millis() > 18000000UL && !workerBusy() && screenSettingsGetAutoReboot()) {  // 5 h
        Serial.println("[RESTART] 5-hour periodic restart");
        Serial.flush();
        delay(100);
        ESP.restart();
    }

    // Weather and data screen refresh scheduler.  All background refreshes
    // are now on-demand via per-screen stale() checks — no hour-change or
    // watchdog bulk-fetch bursts.  The main loop dispatches one queued fetch
    // per iteration when the Core 0 worker is free.
    if (s_wifiOk && timeIsValid() && !s_backlightOff) {
        time_t now = time(nullptr);
        int curHour = localtime(&now)->tm_hour;

        // Periodic NTP re-sync — ESP32 clocks drift over hours/days.
        // A quiet re-sync every 6 h keeps localtime() accurate so the
        // hour-change trigger fires at the right wall-clock hour.
        {
            static unsigned long s_lastNtpSync = 0;
            if (millis() - s_lastNtpSync > 21600000UL) {  // 6 h
                configTime(g_utcOffsetSec, 0, "pool.ntp.org", "time.cloudflare.com");
                s_lastNtpSync = millis();
            }
        }

        // Weather trigger: hour-change, manual refresh, or 2 h staleness backup.
        // Data screens are on-demand via per-screen stale(); weather is the only
        // source that benefits from an hour-change anchor because Open-Meteo's
        // hourly slots are aligned to wall-clock hours.
        bool weatherHour = curHour != s_lastWeatherHour;
        bool weatherStale = (g_weatherUpdatedEpoch > 0) &&
                            (now - (time_t)g_weatherUpdatedEpoch > 7200); // 2 h
        if (!workerBusy() && millis() - s_lastWeatherAttempt > 60000 &&
            (s_refreshAllWeather || weatherHour || weatherStale)) {
            bool includeLocation = s_refreshAllWeather;
            s_refreshAllWeather = false;
            s_lastWeatherAttempt = millis();
            triggerFetch(includeLocation);
        }
    }

    if (s_wifiOk && !workerBusy() && s_refreshQueue && !s_backlightOff) {
        if (s_refreshQueue & REFRESH_FIRES) {
            if (triggerFiresFetch()) s_refreshQueue &= ~REFRESH_FIRES;
        } else if (s_refreshQueue & REFRESH_USGS) {
            if (triggerUsgsFetch()) s_refreshQueue &= ~REFRESH_USGS;
        } else if (s_refreshQueue & REFRESH_OUTAGES) {
            if (triggerOutagesFetch()) s_refreshQueue &= ~REFRESH_OUTAGES;
        } else if (s_refreshQueue & REFRESH_EWS) {
            if (triggerEwsFetch()) s_refreshQueue &= ~REFRESH_EWS;
        } else if (s_refreshQueue & REFRESH_NEWS) {
            if (triggerNewsFetch()) s_refreshQueue &= ~REFRESH_NEWS;
        } else if (s_refreshQueue & REFRESH_VOLCANOES) {
            if (triggerVolcanoesFetch()) s_refreshQueue &= ~REFRESH_VOLCANOES;
        } else if (s_refreshQueue & REFRESH_SOLAR) {
            if (triggerSolarFetch()) s_refreshQueue &= ~REFRESH_SOLAR;
        } else if (s_refreshQueue & REFRESH_MAPQ) {
            if (triggerMapQuakesFetch()) s_refreshQueue &= ~REFRESH_MAPQ;
        } else if (s_refreshQueue & REFRESH_MAPGRID) {
            if (triggerMapGridFetch()) s_refreshQueue &= ~REFRESH_MAPGRID;
        } else if (s_refreshQueue & REFRESH_MAPSTORM) {
            if (triggerMapStormsFetch()) s_refreshQueue &= ~REFRESH_MAPSTORM;
        }
    }
    // Weather fetch completion
    if (s_fetchDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_fetchOk;
        s_fetchDone = false;
        xSemaphoreGive(s_dataMutex);
        if (!ok) s_lastWeatherAttempt = millis();
        s_needsRedraw = true;
    }

    // Fires fetch completion
    if (s_firesDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_firesOk;
        s_firesDone = false;
        g_firesPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 6 || s_screen == 12) s_needsRedraw = true;
    }

    // USGS fetch completion
    if (s_usgsDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_usgsOk;
        s_usgsDone = false;
        g_usgsPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 7) s_needsRedraw = true;
    }

    // MAP quake fetch completion
    if (s_mapQDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_mapQOk;
        s_mapQDone = false;
        g_mapQuakesPending = false;
        xSemaphoreGive(s_dataMutex);
        (void)ok;
        if (s_screen == 12) s_needsRedraw = true;
    }

    // MAP outage fetch completion
    if (s_mapGDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_mapGOk;
        s_mapGDone = false;
        g_mapGridPending = false;
        xSemaphoreGive(s_dataMutex);
        (void)ok;
        if (s_screen == 12) s_needsRedraw = true;
    }

    // MAP storm fetch completion
    if (s_mapSDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_mapSOk;
        s_mapSDone = false;
        g_mapStormsPending = false;
        xSemaphoreGive(s_dataMutex);
        (void)ok;
        if (s_screen == 12) s_needsRedraw = true;
    }

    // WX MAP fetch completion
    if (s_wxMapDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_wxMapOk;
        s_wxMapDone = false;
        g_wxMapPending = false;
        xSemaphoreGive(s_dataMutex);
        (void)ok;
        if (s_screen == 13) s_needsRedraw = true;
    }

    // Meteors fetch completion
    if (s_outagesDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_outagesOk;
        s_outagesDone = false;
        g_outagesPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 8) s_needsRedraw = true;
    }

    // EWS fetch completion
    if (s_ewsDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_ewsOk;
        s_ewsDone = false;
        g_ewsPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 5) s_needsRedraw = true;
    }

    // Volcanoes fetch completion
    if (s_volcanoesDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_volcanoesOk;
        s_volcanoesDone = false;
        g_volcanoesPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 9) s_needsRedraw = true;
    }

    // Solar fetch completion
    if (s_solarDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        s_solarDone = false;
        g_solarPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 3) s_needsRedraw = true;
    }

    // News fetch completion
    if (s_newsDone) {
        xSemaphoreTake(s_dataMutex, portMAX_DELAY);
        bool ok = s_newsOk;
        s_newsDone = false;
        g_newsPending = false;
        xSemaphoreGive(s_dataMutex);
        if (s_screen == 10) s_needsRedraw = true;
    }

    // Clock tick — only update the time text, not a full redraw.  Every page
    // calls drawTopbar with this same label array and none paint above
    // CONTENT_Y, so no page needs excluding.  SOLAR, FIRES, USGS and OUTAGES
    // used to be skipped here, which left their top-bar clock frozen between
    // full redraws (up to an hour on a page nobody navigates away from).
    if (!s_backlightOff && millis() - s_lastMinute > 60000) {
        char timeStr[10]; timeGetShort(timeStr);
        static const char* labels[] = {"NOW","HOURLY","5-DAY","SOLAR","ALERTS","AEWS","FIRES","USGS","OUTAGES","VOLCANOES","NEWS","ALMANAC","MAP","WX MAP","SETTINGS"};
        drawTopbarTime(tft, timeStr, labels[s_screen]);
        s_lastMinute = millis();
    }

    // Deferred double-tap → pause / resume auto-rotation.  Waiting out the
    // triple-tap window keeps tap-tap-tap rebooting instead of toggling.
    if (s_dtPendingMs != 0 && millis() - s_dtPendingMs >= 600) {
        s_dtPendingMs = 0;
        if (screenSettingsGetAutoRotate()) {
            bool wasPaused = isRotationPaused();
            toggleRotationPause();
            if (wasPaused) s_lastAutoRotate = millis();   // resume full interval
            Serial.println(wasPaused ? "[ROTATE] resumed" : "[ROTATE] paused");
        }
    }

    // Auto-rotate through enabled pages
    if (!screenSettingsGetAutoRotate()) {
        if (isRotationPaused()) toggleRotationPause();   // pause is meaningless with rotation off
    } else if (!s_backlightOff && !isRotationPaused() &&
               millis() - s_lastAutoRotate > screenSettingsGetAutoRotateMs()) {
        int start = (s_screen == 14) ? 13 : s_screen;
        int next = screenSettingsGetNextRotatePage(start);
        if (next >= 0) gotoScreen(next);
    }

    // Touch
    TouchEvent evt = touchPoll();
    if (s_swallowTouch) {
        // Drop input until the finger that woke the device is off the glass,
        // then drop the release event too: it would otherwise land as a tap on
        // the page that booted underneath it.
        if (!touchIsHeld()) s_swallowTouch = false;
        evt = TouchEvent();
    }
    if (evt.swipe != SwipeDir::None) s_ttCount = 0;   // any swipe breaks a triple-tap sequence
    if (evt.swipe == SwipeDir::Left) {
        gotoScreen(s_screen + 1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Right) {
        gotoScreen(s_screen - 1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Up && s_screen == 6) {
        screenFiresSwipe(1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Down && s_screen == 6) {
        screenFiresSwipe(-1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Up && s_screen == 7) {
        screenUsgsSwipe(1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Down && s_screen == 7) {
        screenUsgsSwipe(-1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Up && s_screen == 8) {
        screenOutagesSwipe(1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Down && s_screen == 8) {
        screenOutagesSwipe(-1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Up && s_screen == 9) {
        screenVolcanoesSwipe(1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Down && s_screen == 9) {
        screenVolcanoesSwipe(-1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Up && s_screen == 10) {
        screenNewsSwipe(1);
        s_needsRedraw = true;
    } else if (evt.swipe == SwipeDir::Down && s_screen == 10) {
        screenNewsSwipe(-1);
        s_needsRedraw = true;
    } else if (evt.tap == TapEvent::Tap) {
        int tx = evt.tapX, ty = evt.tapY;

        // Content area (between the top and bottom bars).  Taps there are inert
        // on the data screens, so content gestures can't collide with bar
        // navigation or refresh.
        bool contentArea = (ty >= TOPBAR_H && ty < SCREEN_H - BOTBAR_H);
        bool contentTap  = contentArea && (s_screen >= 0 && s_screen <= 10);

        // Double-tap pause is also safe on the rotation-only screens: PLANNER
        // ignores body taps, and the MAP body is inert (its top bar and layer
        // bar keep their own taps).  SETTINGS stays excluded — its checkboxes
        // have their own double-tap.
        bool pauseTap = contentArea &&
                        ((s_screen >= 0 && s_screen <= 11) ||
                         (s_screen == 12 && !screenMapIsControlTap(ty)) ||
                         (s_screen == 13 && !screenMap2IsControlTap(ty)));

        // ── Triple-tap reboot ───────────────────────────────────────────────
        // Three quick taps in the content area (between the top and bottom bars)
        // on screens 0-10 restart the firmware.  Content-area taps on those
        // screens are otherwise inert, so this can't collide with navigation
        // (bottom bar), refresh (top bar), or settings buttons (screen 13).
        {
            if (contentTap) {
                unsigned long now = millis();
                if (s_ttCount == 0 || now - s_ttLastMs > 600) s_ttCount = 1;
                else                                          s_ttCount++;
                s_ttLastMs = now;
                if (s_ttCount >= 3) {
                    s_ttCount = 0;
                    showSplash("Rebooting...");
                    Serial.println("[REBOOT] triple-tap");
                    Serial.flush();
                    delay(400);
                    ESP.restart();
                }
            } else {
                s_ttCount = 0;   // any non-content tap breaks the sequence
            }
        }

        // ── Double-tap → pause / resume auto-rotation ───────────────────────
        // Content-area gating (see pauseTap) so it can't fire from a settings
        // checkbox, the MAP layer bar, or a bar tap.
        // Deferred: a third tap within the reboot window must reboot, not
        // toggle rotation.  The toggle happens below once that window expires.
        if (evt.doubleTap && pauseTap && screenSettingsGetAutoRotate()) {
            s_dtPendingMs = millis();
        }

        int botY = SCREEN_H - BOTBAR_H;
        if (ty >= botY) {
            if (tx < 50)               gotoScreen(s_screen - 1);
            else if (tx > SCREEN_W - 50) gotoScreen(s_screen + 1);
        }
        // Top bar tap → refresh (weather screens 0-2,4; planner 11)
        if (ty < TOPBAR_H && s_wifiOk && !workerBusy() && (s_screen <= 2 || s_screen == 4 || s_screen == 11)) {
            showSplash("Refreshing...");
            triggerFetch(true);
        }
        if (s_screen == 3) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenSolarTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 5) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenEwsTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 6) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenFiresTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 7) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenUsgsTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 8) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenOutagesTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 9) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenVolcanoesTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 10) {
            if (ty < TOPBAR_H && s_wifiOk) {
                screenNewsTap(tft, tx, ty, s_wifiOk);
                s_needsRedraw = true;
            }
        } else if (s_screen == 11) {
            screenPlannerTap(tft, tx, ty, s_wifiOk);
            s_needsRedraw = true;
        } else if (s_screen == 12) {
            if (screenMapTap(tft, tx, ty, s_wifiOk)) s_needsRedraw = true;
        } else if (s_screen == 13) {
            if (screenMap2Tap(tft, tx, ty, s_wifiOk)) s_needsRedraw = true;
        } else if (s_screen == 14) {
            bool changed = screenSettingsTap(tft, tx, ty);
            if (changed) s_needsRedraw = true;
            if (screenSettingsRefreshTapped()) {
                showSplash("Refreshing...");
                s_refreshAllWeather = true;
                s_refreshQueue |= REFRESH_ALL_DATA;
            }
        }
    }

    // ── Sleep timer — backlight off on inactivity ──────────────────────────
    if (evt.swipe != SwipeDir::None || evt.tap != TapEvent::None) {
        s_lastTouchMs = millis();
        if (s_backlightOff) {
            backlightWake();
            if (s_scheduleSleeping) {
                s_schedGraceUntil = millis() + 30000;  // 30s grace before re-sleep
            }
        }
    }

    // ── PWR OFF from the SETTINGS screen ───────────────────────────────────
    // The tap handler draws "Shutting down..." and sets the flag; the panel and
    // backlight work happens here, where the shared sleep helper lives.
    if (screenSettingsPowerOffTapped()) {
        enterDeepSleep(SLEEP_POWER_OFF, 0);
    }

    // ── PWR OFF tap-wake housekeeping ──────────────────────────────────────
    if (s_pwrOffWake) {
        // A 2 s hold anywhere is the "never mind" gesture: straight back to
        // sleep, no trip through SETTINGS needed.  There is deliberately no
        // timed auto-off — once woken, the station stays on until the user
        // turns it off.
        if (!s_swallowTouch && touchIsHeld()) {
            if (s_touchHeldSince == 0) s_touchHeldSince = millis();
            else if (millis() - s_touchHeldSince >= PWR_SLEEP_HOLD_MS) {
                Serial.println("[SLEEP] hold after PWR OFF wake — back to sleep");
                Serial.flush();
                // Let the finger come off first: entering deep sleep with it
                // still on the glass re-arms EXT0 on the same contact and wakes
                // the chip straight back up, which only gets rejected again.
                unsigned long rel = millis();
                while (touchIsHeld() && millis() - rel < 3000UL) delay(10);
                enterDeepSleep(SLEEP_POWER_OFF, 0);
            }
        } else {
            s_touchHeldSince = 0;
        }
    }

    int slpSecs = screenSettingsGetSleepTimerSecs();
    if (slpSecs > 0 && !g_invert && !s_backlightOff) {
        if (millis() - s_lastTouchMs >= (unsigned long)slpSecs * 1000UL) {
            backlightSleep();
        }
    }

    // ── Schedule-based sleep ──────────────────────────────────────────────────
    // Deep-sleeps through the configured daily window (e.g. 10PM–7AM) instead
    // of idling with WiFi, the panel and the CPU awake.  The window is enforced
    // only after 30 s without a touch, so the screen stays usable overnight.
    {
        bool schedEnabled = screenSettingsGetScheduleEnabled();

        // Schedule was disabled while sleeping → wake up now
        if (!schedEnabled && s_scheduleSleeping) {
            s_scheduleSleeping = false;
            if (s_backlightOff) backlightWake();
        }

        if (schedEnabled && !g_invert && timeIsValid()) {
            time_t now = time(nullptr);
            int curHour = localtime(&now)->tm_hour;
            int sleepHr  = screenSettingsGetSleepHour();
            int wakeHr   = screenSettingsGetWakeHour();

            bool inWindow;
            if (sleepHr < wakeHr) {
                // Same-day window, e.g. midnight–7AM
                inWindow = (curHour >= sleepHr && curHour < wakeHr);
            } else {
                // Overnight window, e.g. 10PM–7AM
                inWindow = (curHour >= sleepHr || curHour < wakeHr);
            }

            bool idleEnough = millis() - s_lastTouchMs >= 30000UL;
            if (inWindow && idleEnough && millis() > s_schedGraceUntil) {
                s_scheduleSleeping = true;
                enterScheduledSleep(wakeHr);   // deep sleep; does not return
            } else if (!inWindow && s_scheduleSleeping) {
                s_scheduleSleeping = false;
                if (s_backlightOff) backlightWake();
            }
        }
    }

    screenshotLoop();
    if (screenshotNeedsRedraw()) s_needsRedraw = true;

    // Serial commands: '0'-'9' = screens 0-9, 'A' = Settings (13),
    // 'B' = News (10), 'C' = Almanac (11), 'D' = Map (12),
    // 'R' = ready, 'S' = capture, 'X' + line = display alias for the topbar city
    if (Serial.available()) {
        int cmd = Serial.read();
#ifdef BENCH_PWR_SERIAL
        // Bench-only build: 'P' enters the same PWR OFF path as the settings
        // button, so the sleep/wake cycle can be exercised over serial without
        // a finger on the panel.  Not compiled into release builds.
        if (cmd == 'P' || cmd == 'p') {
            Serial.println("[SLEEP] PWR OFF (bench command)");
            Serial.flush();
            enterDeepSleep(SLEEP_POWER_OFF, 0);
        }
#endif
        if (cmd == 'R' || cmd == 'r') {
            Serial.println("READY");
        }
        if (cmd == 'M' || cmd == 'm') {
            // Cycle through MADCTL combos 0→1→2→3→0
            int cur = 3;
            if      (s_madctl == (TFT_MAD_MV | TFT_MAD_BGR))                cur = 0;
            else if (s_madctl == (TFT_MAD_MV | TFT_MAD_MY | TFT_MAD_BGR))  cur = 1;
            else if (s_madctl == 0x00)                                       cur = 2;
            cur = (cur + 1) & 3;
            s_madctl = madctlForCombo(cur);
            nvsPutInt("madctl", s_madctl);
            nvsPutInt("cal_ver", CURRENT_CAL_VER);   // manual override counts as calibrated
            applyRotation();
            Serial.print("MADCTL_MODE:");
            Serial.println(cur);
            s_needsRedraw = true;
        }
        if (cmd == 'T' || cmd == 't') {
            int rot = (touchGetRotation() + 1) % 4;
            touchSetRotation(rot);
            nvsPutInt("touch_cal", 1);   // skip first-boot calibration from now on
            Serial.print("TOUCH_ROT:");
            Serial.println(rot);
            s_needsRedraw = true;
        }
        if (cmd >= '0' && cmd <= '9') {
            int n = cmd - '0';
            backlightWake();
            gotoScreen(n);
            redraw();
        } else if (cmd == 'A' || cmd == 'a') {
            backlightWake();
            gotoScreen(14);
            redraw();
        } else if (cmd == 'D' || cmd == 'd') {
            backlightWake();
            gotoScreen(12);                     // Map
            redraw();
        } else if (cmd == 'W' || cmd == 'w') {
            backlightWake();
            gotoScreen(13);                     // WX Map
            redraw();
        } else if (cmd == 'B' || cmd == 'b') {
            backlightWake();
            gotoScreen(10);                     // News
            redraw();
        } else if (cmd == 'C' || cmd == 'c') {
            backlightWake();
            gotoScreen(11);                     // Almanac (planner)
            redraw();
        } else if (cmd == 'X' || cmd == 'x') {
            // 'X' followed by a line sets the display alias for the topbar city
            // (empty line clears it). Lat/lon and every API call stay real.
            char alias[sizeof(g_location.city)] = {};
            size_t n = 0;
            unsigned long t0 = millis();
            while (millis() - t0 < 2000) {
                if (!Serial.available()) { delay(5); continue; }
                char c = (char)Serial.read();
                if (c == '\n' || c == '\r') break;
                if (n < sizeof(alias) - 1) alias[n++] = c;
            }
            alias[n] = '\0';
            locationSetAlias(alias);
            s_needsRedraw = true;
            Serial.printf("CITY:%s\n", g_location.city);
        }
#if CAPTURE_SPRITE
        if (cmd == 'L' || cmd == 'l') {
            // Splash art for the screenshot gallery. The panel has already
            // finished booting by the time a capture can run, so redraw the
            // splash into the capture sprite and dump it like 'S'.
            if (s_capReady) {
                // The sprite still holds whatever was drawn into it last (the
                // previous page), and the splash does not clear the background —
                // without this the dump shows the last screen bleeding through.
                s_capSpr->fillSprite(COL_BG);
                showSplashTo(*s_capSpr, "");
                Serial.print("RGB332:");
                Serial.write((uint8_t*)s_capSpr->getPointer(), SCREEN_W * SCREEN_H);
                Serial.flush();
            } else {
                Serial.println("OOM:no sprite");
            }
        }
        if (cmd == 'Z' || cmd == 'z') {
            // Keypad screenshots: 'Z' empty, 'z' with 96015 typed in.
            screenSettingsZipOpen(cmd == 'z' ? "96015" : "");
            s_screen = 14;
            s_needsRedraw = true;
        }
        if (cmd == 'q') {
            // ZIP geocoding self-test (no save).
            float lat = 0, lon = 0;
            char city[32] = {}, region[32] = {}, tz[48] = {};
            int off = 0;
            bool ok = locationZipLookup("96015", &lat, &lon, city, sizeof(city),
                                        region, sizeof(region), tz, sizeof(tz), &off);
            Serial.printf("ZIPTEST:%d %.4f,%.4f %s,%s %s %d\n", ok, lat, lon, city, region, tz, off);
        }
#endif
        if (cmd == 'S' || cmd == 's') {
            // Force backlight on and redraw so GRAM is fresh for capture
            bool blWasOff = s_backlightOff;
            backlightWake();

            // Capture diagnostics: which path ran, and whether the preallocated
            // sprite is present. Printed before RGB332: so the capture script's
            // marker search ignores it.
            Serial.printf("HEAP:%u,max:%u,spr:%d\n",
                          ESP.getFreeHeap(), ESP.getMaxAllocHeap(), s_capReady ? 1 : 0);

            if (s_capReady) {
                redrawTo(*s_capSpr);
                Serial.print("RGB332:");
                Serial.write((uint8_t*)s_capSpr->getPointer(), SCREEN_W * SCREEN_H);
                Serial.flush();
            } else {
                // Sprite did not fit — render to the panel and read it back.
                redraw();
                uint16_t lineBuf[SCREEN_W];   // 640 bytes on stack
                Serial.print("RGB332:");
                for (int y = 0; y < SCREEN_H; y++) {
                    tft.readRect(0, y, SCREEN_W, 1, lineBuf);
                    for (int x = 0; x < SCREEN_W; x++) {
                        uint16_t c = lineBuf[x];
                        uint8_t b = ((c >> 13) & 0x07) << 5
                                  | ((c >>  8) & 0x07) << 2
                                  | ((c >>  3) & 0x03);
                        Serial.write(b);
                    }
                }
                Serial.flush();
            }

            // Restore backlight if it was off before capture
            if (blWasOff) backlightSleep();
        }
    }

    // Skip redraw while worker writes data globals on Core 0, and while the
    // panel is blanked — backlightWake() queues a fresh frame.
    if (!s_backlightOff && s_needsRedraw && !workerBusy()) redraw();

    // Touch polling has to keep running to see the wake tap, but 20 Hz is
    // plenty while there is nothing on screen to respond to.
    delay(s_backlightOff ? 50 : 20);
}
