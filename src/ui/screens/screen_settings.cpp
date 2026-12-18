#include "screen_settings.h"
#include "../theme.h"
#include "../theme_color.h"
#include "../widgets.h"
#include "../signfont.h"
#include "../../config/config.h"
#include "../../config/nvs_config.h"
#include "../../modules/weather.h"
#include "../../modules/location.h"
#include "../../modules/time_sync.h"
#include "../../modules/brightness.h"
#include "../../touch/touch.h"
#include <WiFi.h>
#include <cstdio>
#include <cstring>

// ── Layout constants ──────────────────────────────────────────────────────────
// Section 1 — Sleep Timer
#define SLP_LABEL_Y   (CONTENT_Y + 4)    // 27
#define SLP_BTN_Y0    (SLP_LABEL_Y + 9)  // 36
#define SLP_BTN_H     13
#define SLP_COUNT      5
#define SLP_GAP        2
// The row spans the same left-column width as the SCHED / SLEEP / WAKE row
// below it; the last button takes the leftover so the two rows end level.
#define SLP_AVAIL     (BTN_X1 - 4 - SEC2_X)
#define SLP_BTN_W     ((SLP_AVAIL - (SLP_COUNT - 1) * SLP_GAP) / SLP_COUNT)
#define SLP_LAST_W    ((SEC2_X + SLP_AVAIL) - \
                       (SEC2_X + (SLP_COUNT - 1) * (SLP_BTN_W + SLP_GAP)))

// Schedule row — 3 buttons under sleep timer
#define SCHED_BTN_Y    (SLP_BTN_Y0 + SLP_BTN_H + 1)   // 50
#define SCHED_PAD      1
#define SLEEP_W        64
#define SCHED_GAP      2
#define SCHED_COUNT    5
#define WAKE_COUNT     5

// Dynamic button geometry (computed during draw, used by both draw & tap)
static int s_schedX1 = 0, s_schedW = 0;
static int s_schedX2 = 0, s_sleepW = 0;
static int s_schedX3 = 0, s_wakeW  = 0;

// Right column — 2×2 grid. Narrower than the 65 px it was: the labels are
// 39-46 px at the 8 px face, so 54 px still leaves 4-7 px either side and the
// freed 22 px goes to the sleep-timer rows on the left.
#define BTN_X1       202
#define BTN_X2       (BTN_X1 + BTN_SQ_W + 2)   // 247
#define BTN_SQ_W     54
#define BTN_SQ_H     18

#define EINK_X       BTN_X1
#define EINK_Y       SLP_LABEL_Y               // 27
#define PWR_X        BTN_X2
#define PWR_Y        SLP_LABEL_Y               // 27
#define REFRESH_X    BTN_X1
#define REFRESH_Y    (EINK_Y + BTN_SQ_H + 2)   // 47
#define LOC_X        BTN_X2
#define LOC_Y        (EINK_Y + BTN_SQ_H + 2)   // 47

// Divider between info and controls
#define DIV1_Y       67    // tightened from 79

// Section 2 — Brightness + Rotate + Page checkboxes (middle)
#define SEC2_X       8
#define SEC2_W       (SCREEN_W - 2 * SEC2_X)   // 304

// Section titles sit 2 px under the block above them and their controls start
// 4 px under the title's ink (cursor = previous block bottom + 2, controls =
// cursor + 13). The SLEEP TIMER title itself is 2 px under the content top.
#define BRI_LABEL_Y  (DIV1_Y + 4)               // 71, title cursor at -6 = 65
#define BRI_BTN_Y0   (BRI_LABEL_Y + 7)          // 78
#define BRI_BTN_H    18
#define BRI_BTN_W    ((SEC2_W - (BRI_LEVELS - 1) * 3) / BRI_LEVELS)  // 48

#define ROT_LABEL_Y  (BRI_BTN_Y0 + BRI_BTN_H + 6)   // 102, title cursor at -4 = 98
#define ROT_BTN_Y0   (ROT_LABEL_Y + 9)               // 111
#define ROT_BTN_H    16
#define ROT_BTN_COUNT 5
#define ROT_BTN_W    ((SEC2_W - (ROT_BTN_COUNT - 1) * 3) / ROT_BTN_COUNT)  // 58

// Page rotation — 2 rows × 7 columns, all 14 cells real.  PAGE_COUNT is the
// number of rotation pages (0-13, MAP and WX MAP last); SETTINGS is screen
// 14 and is not part of the rotation.
#define PAGE_LABEL_Y (ROT_BTN_Y0 + ROT_BTN_H + 6)    // 133, title cursor at -4 = 129
#define PAGE_BTN_Y0  (PAGE_LABEL_Y + 9)               // 142
#define PAGE_BTN_H   18
#define PAGE_GAP     2
#define PAGE_COUNT   14
#define PAGE_GRID    14
#define PAGE_COLS    7
#define PAGE_ROWS    2
#define PAGE_ROW_GAP 2
#define PAGE_BTN_W   ((SEC2_W - (PAGE_COLS - 1) * PAGE_GAP) / PAGE_COLS)  // 41

// Section 3 — Theme Color (bottom)
#define THEME_LABEL_Y (PAGE_BTN_Y0 + PAGE_ROWS * PAGE_BTN_H + (PAGE_ROWS - 1) * PAGE_ROW_GAP + 4)  // 178
#define SWATCH_Y0     (THEME_LABEL_Y + 9)  // 187
#define SWATCH_H      20
#define SWATCH_W      ((SEC2_W - (THEME_COUNT - 1) * 2) / THEME_COUNT)  // 32
#define SWATCH_PAD    2

// ── Sleep constants ──────────────────────────────────────────────────────────
static const char *s_slpLabels[SLP_COUNT] = {"OFF","15s","30s","1m","5m"};
static const uint32_t s_slpSecs[SLP_COUNT] = {0, 15, 30, 60, 300};

static int s_slpTimer = -1;   // cached NVS value

static int slpCacheLoad() {
    if (s_slpTimer < 0) {
        s_slpTimer = nvsGetInt("slp_timer", 0);
        if (s_slpTimer < 0 || s_slpTimer >= SLP_COUNT) s_slpTimer = 0;
    }
    return s_slpTimer;
}

static void slpCacheSave() {
    nvsPutInt("slp_timer", s_slpTimer);
}

// ── Schedule state ──────────────────────────────────────────────────────────
static const int   s_sleepHours[SCHED_COUNT] = {20, 21, 22, 23, 0};
static const char *s_sleepHourLabels[SCHED_COUNT] = {"8PM","9PM","10PM","11PM","12AM"};
static const int   s_wakeHours[WAKE_COUNT]   = {5, 6, 7, 8, 9};
static const char *s_wakeHourLabels[WAKE_COUNT]   = {"5AM","6AM","7AM","8AM","9AM"};

static bool s_schedEnabled   = false;
static int  s_sleepHourIdx   = 2;    // default: 10PM
static int  s_wakeHourIdx    = 2;    // default: 7AM
static bool s_schedLoaded    = false;

static void schedLoad() {
    if (s_schedLoaded) return;
    s_schedEnabled = nvsGetInt("sched_en", 0) != 0;
    s_sleepHourIdx = nvsGetInt("sched_slp", 2);
    if (s_sleepHourIdx < 0 || s_sleepHourIdx >= SCHED_COUNT) s_sleepHourIdx = 2;
    s_wakeHourIdx  = nvsGetInt("sched_wke", 2);
    if (s_wakeHourIdx  < 0 || s_wakeHourIdx  >= WAKE_COUNT)  s_wakeHourIdx  = 2;
    s_schedLoaded = true;
}

static void schedSave() {
    nvsPutInt("sched_en", s_schedEnabled ? 1 : 0);
    nvsPutInt("sched_slp", s_sleepHourIdx);
    nvsPutInt("sched_wke", s_wakeHourIdx);
}

static const char *s_briLabels[BRI_LEVELS] = {"AUTO","DIM","LOW","MED","HIGH","MAX"};
static bool s_refreshRequested = false;
static bool s_pwrOffRequested = false;

// ── Location (ZIP) entry, opened from the old REFRESH button ──────────────
// A typed ZIP overrides where the data comes from; the value is stored in the
// same loc_* NVS keys the automatic /geo lookup uses, and the device reboots
// so time sync and every fetch start on the new coordinates.
static bool s_zipMode = false;
static char s_zip[6]  = {};
static int  s_zipLen  = 0;
static char s_zipMsg[24] = {};

#define ZIP_BOX_W   28
#define ZIP_BOX_H   20
#define ZIP_BOX_GAP 4
#define ZIP_KEY_W   84
#define ZIP_KEY_H   26
#define ZIP_KEY_GAP 4
#define ZIP_KEY_X0  ((SCREEN_W - (3 * ZIP_KEY_W + 2 * ZIP_KEY_GAP)) / 2)
#define ZIP_KEY_Y0  (CONTENT_Y + 67)

static const char *s_zipKeys[4][3] = {
    {"1","2","3"}, {"4","5","6"}, {"7","8","9"}, {"DEL","0","OK"},
};

static void zipKey(TFT_eSPI &tft, int x, int y, int w, int h,
                   const char *label, int size) {
    tft.fillRect(x, y, w, h, COL_INPUTBG);
    tft.drawRect(x, y, w, h, COL_THEME_DIM);
    int ih = (size == SIGN_SM) ? 7 : 11;
    signCenter(tft, label, x + w / 2, y + (h - ih) / 2 - 2, size, g_themeColor, COL_INPUTBG);
}

static void drawZipKeypad(TFT_eSPI &tft) {
    signCenter(tft, "SET LOCATION", SCREEN_W / 2, CONTENT_Y + 4,
               SIGN_SM, g_themeColor, COL_BG);

    // CANCEL / AUTO
    zipKey(tft, 6, CONTENT_Y + 2, 70, 18, "CANCEL", SIGN_SM);
    zipKey(tft, SCREEN_W - 76, CONTENT_Y + 2, 70, 18, "AUTO", SIGN_SM);

    // Five ZIP digit boxes
    int total = 5 * ZIP_BOX_W + 4 * ZIP_BOX_GAP;
    int bx0 = (SCREEN_W - total) / 2;
    int by = CONTENT_Y + 24;
    for (int i = 0; i < 5; i++) {
        int x = bx0 + i * (ZIP_BOX_W + ZIP_BOX_GAP);
        tft.drawRect(x, by, ZIP_BOX_W, ZIP_BOX_H,
                     (i == s_zipLen) ? g_themeColor : COL_THEME_DIM);
        if (i < s_zipLen) {
            char one[2] = { s_zip[i], '\0' };
            signCenter(tft, one, x + ZIP_BOX_W / 2, by + 2, SIGN_MD, COL_WHITE, COL_BG);
        }
    }

    if (s_zipMsg[0]) {
        signCenter(tft, s_zipMsg, SCREEN_W / 2, CONTENT_Y + 49, SIGN_SM, COL_AMBER, COL_BG);
    }

    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) {
            int x = ZIP_KEY_X0 + c * (ZIP_KEY_W + ZIP_KEY_GAP);
            int y = ZIP_KEY_Y0 + r * (ZIP_KEY_H + ZIP_KEY_GAP);
            const char *k = s_zipKeys[r][c];
            zipKey(tft, x, y, ZIP_KEY_W, ZIP_KEY_H, k,
                   strlen(k) == 1 ? SIGN_MD : SIGN_SM);
        }
    }
}

static bool zipTap(TFT_eSPI &tft, int16_t tx, int16_t ty) {
    // Top buttons
    if (ty >= CONTENT_Y + 2 && ty < CONTENT_Y + 20) {
        if (tx >= 6 && tx < 76) {
            s_zipMode = false;
            s_zipMsg[0] = '\0';
            return true;
        }
        if (tx >= SCREEN_W - 76 && tx < SCREEN_W - 6) {
            if (WiFi.status() != WL_CONNECTED) {
                snprintf(s_zipMsg, sizeof(s_zipMsg), "No WiFi");
                return true;
            }
            if (locationSetAuto()) {
                signCenter(tft, "Location set", SCREEN_W / 2, CONTENT_Y + 49,
                           SIGN_SM, g_themeColor, COL_BG);
                delay(900);
                ESP.restart();
            }
            snprintf(s_zipMsg, sizeof(s_zipMsg), "Lookup failed");
            return true;
        }
    }

    // Keypad
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 3; c++) {
            int x = ZIP_KEY_X0 + c * (ZIP_KEY_W + ZIP_KEY_GAP);
            int y = ZIP_KEY_Y0 + r * (ZIP_KEY_H + ZIP_KEY_GAP);
            if (tx < x || tx >= x + ZIP_KEY_W || ty < y || ty >= y + ZIP_KEY_H) continue;
            const char *k = s_zipKeys[r][c];
            if (!strcmp(k, "DEL")) {
                if (s_zipLen > 0) s_zip[--s_zipLen] = '\0';
            } else if (!strcmp(k, "OK")) {
                if (s_zipLen == 5) {
                    if (WiFi.status() != WL_CONNECTED) {
                        snprintf(s_zipMsg, sizeof(s_zipMsg), "No WiFi");
                    } else if (locationSetZip(s_zip)) {
                        signCenter(tft, "Location set", SCREEN_W / 2, CONTENT_Y + 49,
                                   SIGN_SM, g_themeColor, COL_BG);
                        delay(900);
                        ESP.restart();
                    } else {
                        snprintf(s_zipMsg, sizeof(s_zipMsg), "ZIP not found");
                    }
                }
            } else if (s_zipLen < 5) {
                s_zip[s_zipLen++] = k[0];
                s_zip[s_zipLen] = '\0';
            }
            return true;
        }
    }
    return false;
}

void screenSettingsZipOpen(const char *prefill) {
    s_zipMode = true;
    s_zipLen = 0;
    s_zip[0] = '\0';
    s_zipMsg[0] = '\0';
    if (prefill) {
        for (int i = 0; prefill[i] && i < 5; i++) s_zip[s_zipLen++] = prefill[i];
        s_zip[s_zipLen] = '\0';
    }
}

// ── Auto-reboot toggle ──────────────────────────────────────────────────────
static bool s_autoReboot = true;   // default ON

static void autoRebootLoad() {
    s_autoReboot = nvsGetInt("auto_rst", 1) != 0;
}

static void autoRebootSave() {
    nvsPutInt("auto_rst", s_autoReboot ? 1 : 0);
}

// ── Auto-rotate state ─────────────────────────────────────────────────────────
static const uint32_t s_rotMs[]     = { 0, 5000, 10000, 30000, 60000 };
static const char    *s_rotLabels[] = { "OFF", "5s", "10s", "30s", "1m" };
static int   s_autoRotSel    = 0;
static bool  s_autoRotLoaded = false;

static void autoRotLoad() {
    if (s_autoRotLoaded) return;
    s_autoRotSel = nvsGetInt("arot_sel", 0);
    if (s_autoRotSel < 0 || s_autoRotSel >= ROT_BTN_COUNT) s_autoRotSel = 0;
    s_autoRotLoaded = true;
}

// ── Page rotation mask ────────────────────────────────────────────────────────
// v5 layout (14 pages): NOW=0,HOURLY=1,5DAY=2,SOLAR=3,ALERTS=4,AEWS=5,
//   FIRES=6,USGS=7,OUTAGES=8,VOLCANOES=9,NEWS=10,PLANNER=11,MAP=12,WXMAP=13
// Migration: v4 keeps its bits and gets WX MAP (bit 13) turned on by default;
// older layouts go through the same v2→v4 path as before.
static uint16_t s_pageMask  = 0x3FFF;
static bool     s_pageLoaded = false;

static void pageMaskLoad() {
    if (s_pageLoaded) return;
    int v5 = nvsGetInt("page_mask_v5", -1);
    if (v5 >= 0) {
        s_pageMask = (uint16_t)v5;
    } else {
        uint16_t mask;
        int v4 = nvsGetInt("page_mask_v4", -1);
        if (v4 >= 0) {
            mask = (uint16_t)v4;
        } else {
            int v3 = nvsGetInt("page_mask_v3", -1);
            if (v3 >= 0) {
                mask = (uint16_t)v3;
            } else {
                // Migrate from v2 or from the original single-byte page_mask
                int v2 = nvsGetInt("page_mask_v2", -1);
                uint16_t old;
                if (v2 >= 0) {
                    old = (uint16_t)v2;
                } else {
                    uint16_t pm = (uint16_t)nvsGetInt("page_mask", 0x3FF);
                    old = (pm & 0x000F) | 0x0010 | ((pm & 0x03F0) << 1);
                }
                // Bits 0-4 unchanged, bit 5 (AEWS) = ON, old bits 5-10 → new bits 6-11
                mask = (old & 0x1F) | (1u << 5) | ((old & 0x7E0u) << 1);
            }
            mask |= (1u << 12);   // MAP defaults ON
        }
        mask |= (1u << 13);       // WX MAP (new) defaults ON
        if (mask == 0) mask = 0x3FFF;
        s_pageMask = mask;
        nvsPutInt("page_mask_v5", s_pageMask);
    }
    if (s_pageMask == 0) s_pageMask = 0x3FFF;
    s_pageLoaded = true;
}

static void pageMaskSave() {
    nvsPutInt("page_mask_v5", s_pageMask);
}

// ── Favorite mask ────────────────────────────────────────────────────────────
static uint16_t s_favMask  = 0x0000;
static bool     s_favLoaded = false;

static void favMaskLoad() {
    if (s_favLoaded) return;
    int v4 = nvsGetInt("fav_mask_v4", -1);
    if (v4 >= 0) {
        s_favMask = (uint16_t)v4;
    } else {
        int v3 = nvsGetInt("fav_mask_v3", -1);
        if (v3 >= 0) {
            s_favMask = (uint16_t)v3;
        } else {
            // Migrate from v2 fav_mask — bits 0-4 unchanged, old bits 5-10 → new 6-11
            uint16_t old = (uint16_t)nvsGetInt("fav_mask", 0x0000);
            s_favMask = (old & 0x1F) | ((old & 0x7E0u) << 1);
        }
        nvsPutInt("fav_mask_v4", s_favMask);
    }
    s_favLoaded = true;
}

static void favMaskSave() {
    nvsPutInt("fav_mask_v4", s_favMask);
}

// ── Double-tap state for favorite toggle ─────────────────────────────────────
static int          s_lastTapPage = -1;
static unsigned long s_lastTapMs   = 0;

// ── Rotation alternation state ───────────────────────────────────────────────
static int s_lastFavPage = -1;   // last favorite shown in rotation
static int s_lastRegPage = -1;   // last regular shown in rotation

bool screenSettingsGetPageEnabled(int page) {
    pageMaskLoad();
    if (page < 0 || page >= PAGE_COUNT) return false;
    return (s_pageMask >> page) & 1;
}

bool screenSettingsIsFavorite(int page) {
    favMaskLoad();
    if (page < 0 || page >= PAGE_COUNT) return false;
    return (s_favMask >> page) & 1;
}

int screenSettingsGetNextRotatePage(int current) {
    pageMaskLoad();
    favMaskLoad();

    // ── No favorites: original round-robin behavior ──────────────────────
    if (s_favMask == 0) {
        if (s_pageMask == 0) return -1;
        for (int i = 1; i <= PAGE_COUNT; i++) {
            int p = (current + i) % PAGE_COUNT;
            if ((s_pageMask >> p) & 1) return p;
        }
        return -1;
    }

    // ── Favorites active: alternate fav / regular ────────────────────────
    bool currentIsFav = (s_favMask >> current) & 1;

    if (currentIsFav) {
        // Just showed a favorite → find next regular
        int start = (s_lastRegPage >= 0) ? s_lastRegPage : current;
        for (int i = 1; i <= PAGE_COUNT; i++) {
            int p = (start + i) % PAGE_COUNT;
            if (((s_pageMask >> p) & 1) && !((s_favMask >> p) & 1)) {
                s_lastRegPage = p;
                return p;
            }
        }
        // No regulars available — fall through to favorite round-robin
    }

    // Show a favorite next (either current was regular, or no regulars exist)
    {
        int start = (s_lastFavPage >= 0) ? s_lastFavPage : current;
        for (int i = 1; i <= PAGE_COUNT; i++) {
            int p = (start + i) % PAGE_COUNT;
            if ((s_favMask >> p) & 1) {
                s_lastFavPage = p;
                return p;
            }
        }
    }

    // Fallback (shouldn't be reached if favMask != 0, but be safe)
    return -1;
}

// ── Drawing ───────────────────────────────────────────────────────────────────
void screenSettingsDraw(TFT_eSPI &tft, bool wifiOk) {
    char timeStr[10]; timeGetShort(timeStr);
    drawTopbar(tft, g_location.valid ? g_location.city : "", "SETTINGS", timeStr, wifiOk);
    char dateStr[28]; timeGetDateLong(dateStr, sizeof(dateStr));
    drawBottombar(tft, dateStr, 14, 15);
    tft.fillRect(0, CONTENT_Y, SCREEN_W, CONTENT_H, COL_BG);

    if (s_zipMode) { drawZipKeypad(tft); return; }

    slpCacheLoad();

    // ── Section 1: Sleep Timer ──────────────────────────────────────────────────
    signText(tft, "SLEEP TIMER", SEC2_X, SLP_LABEL_Y - 4, SIGN_SM, g_themeColor, COL_BG);

    for (int i = 0; i < SLP_COUNT; i++) {
        int bx = SEC2_X + i * (SLP_BTN_W + SLP_GAP);
        int bw = (i == SLP_COUNT - 1) ? SLP_LAST_W : SLP_BTN_W;
        int by = SLP_BTN_Y0;
        tft.fillRect(bx, by, bw, SLP_BTN_H, COL_INPUTBG);
        if (i == s_slpTimer) {
            tft.drawRect(bx - 1, by - 1, bw + 2, SLP_BTN_H + 2, g_themeColor);
            tft.setTextColor(g_themeColor, COL_INPUTBG);
        } else {
            tft.drawRect(bx, by, bw, SLP_BTN_H, COL_THEME_DIM);
            tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
        }
        // The row now runs right up to the LIGHT OFF column, so the labels go
        // up a size from the 8 px face.
        int tw = signWidthTracked(tft, s_slpLabels[i], SIGN_SM, 1);
        signTextTracked(tft, s_slpLabels[i], bx + (bw - tw) / 2, by + 1,
                        SIGN_SM, 1,
                        i == s_slpTimer ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
    }

    // ── Schedule row ───────────────────────────────────────────────────────────
    schedLoad();
    {
        int by = SCHED_BTN_Y;

        // Measure text and compute tight-fit button widths
        int schedTw = signWidthTracked(tft, "SCHED", SIGN_XS, 1);

        char sleepBuf[12];
        snprintf(sleepBuf, sizeof(sleepBuf), "SLEEP %s", s_sleepHourLabels[s_sleepHourIdx]);
        int sleepTw = signWidthTracked(tft, sleepBuf, SIGN_XS, 1);

        char wakeBuf[12];
        snprintf(wakeBuf, sizeof(wakeBuf), "WAKE %s", s_wakeHourLabels[s_wakeHourIdx]);
        int wakeTw = signWidthTracked(tft, wakeBuf, SIGN_XS, 1);

        int schedW = schedTw + SCHED_PAD * 2;
        int sleepW = SLEEP_W;   // fixed width, leave as is
        int wakeW  = wakeTw + SCHED_PAD * 2;

        // Stretch the three across the full left column so they end level with
        // the sleep-timer row, 4 px short of the LIGHT OFF buttons.
        int avail = (BTN_X1 - 4) - SEC2_X;
        int base  = schedW + sleepW + wakeW + SCHED_GAP * 2;
        if (base < avail) {
            int extra = avail - base;
            int add   = extra / 3;
            schedW += add;
            sleepW += add;
            wakeW  += extra - 2 * add;
        }

        int x1 = SEC2_X;
        int x2 = x1 + schedW + SCHED_GAP;
        int x3 = x2 + sleepW + SCHED_GAP;

        // Save for tap hit-testing
        s_schedX1 = x1; s_schedW = schedW;
        s_schedX2 = x2; s_sleepW = sleepW;
        s_schedX3 = x3; s_wakeW  = wakeW;

        // Button 1: Schedule toggle (tight-fit, themed like other buttons)
        {
            tft.fillRect(x1, by, schedW, SLP_BTN_H, COL_INPUTBG);
            if (s_schedEnabled) {
                tft.drawRect(x1 - 1, by - 1, schedW + 2, SLP_BTN_H + 2, g_themeColor);
                tft.setTextColor(g_themeColor, COL_INPUTBG);
            } else {
                tft.drawRect(x1, by, schedW, SLP_BTN_H, COL_THEME_DIM);
                tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
            }
            signTextTracked(tft, "SCHED", x1 + (schedW - schedTw) / 2, by + 2,
                            SIGN_XS, 1,
                            s_schedEnabled ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
        }
        // Button 2: Sleep time (unchanged)
        {
            tft.fillRect(x2, by, sleepW, SLP_BTN_H, COL_INPUTBG);
            if (s_schedEnabled) {
                tft.drawRect(x2 - 1, by - 1, sleepW + 2, SLP_BTN_H + 2, g_themeColor);
                tft.setTextColor(g_themeColor, COL_INPUTBG);
            } else {
                tft.drawRect(x2, by, sleepW, SLP_BTN_H, COL_THEME_DIM);
                tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
            }
            signTextTracked(tft, sleepBuf, x2 + (sleepW - sleepTw) / 2, by + 2,
                            SIGN_XS, 1,
                            s_schedEnabled ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
        }
        // Button 3: Wake time (tight-fit)
        {
            tft.fillRect(x3, by, wakeW, SLP_BTN_H, COL_INPUTBG);
            if (s_schedEnabled) {
                tft.drawRect(x3 - 1, by - 1, wakeW + 2, SLP_BTN_H + 2, g_themeColor);
                tft.setTextColor(g_themeColor, COL_INPUTBG);
            } else {
                tft.drawRect(x3, by, wakeW, SLP_BTN_H, COL_THEME_DIM);
                tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
            }
            signTextTracked(tft, wakeBuf, x3 + (wakeW - wakeTw) / 2, by + 2,
                            SIGN_XS, 1,
                            s_schedEnabled ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
        }
    }

    // ── Right column: 2×2 grid (same style as brightness buttons) ─────────────
    // Top-left: E-Ink toggle
    {
        tft.fillRect(EINK_X, EINK_Y, BTN_SQ_W, BTN_SQ_H, COL_INPUTBG);
        if (invertGet()) {
            tft.drawRect(EINK_X - 1, EINK_Y - 1, BTN_SQ_W + 2, BTN_SQ_H + 2, COL_WHITE);
            tft.drawRect(EINK_X - 2, EINK_Y - 2, BTN_SQ_W + 4, BTN_SQ_H + 4, COL_WHITE);
            tft.setTextColor(COL_BG, COL_INPUTBG);
        } else {
            tft.drawRect(EINK_X, EINK_Y, BTN_SQ_W, BTN_SQ_H, g_themeColor);
            tft.setTextColor(g_themeColor, COL_INPUTBG);
        }
        const char *einkLabel = "E - I N K";   // no ON/OFF suffix
        int elw = tinyWidth(tft, einkLabel);
        tinyText(tft, einkLabel, EINK_X + (BTN_SQ_W - elw) / 2, EINK_Y + (BTN_SQ_H - 8) / 2 + 2,
                  invertGet() ? COL_BG : g_themeColor, COL_INPUTBG);
    }

    // Top-right: Power Off
    {
        tft.fillRect(PWR_X, PWR_Y, BTN_SQ_W, BTN_SQ_H, COL_INPUTBG);
        tft.drawRect(PWR_X, PWR_Y, BTN_SQ_W, BTN_SQ_H, COL_RED);
        const char *pwrLabel = "P O W E R";
        int plw = tinyWidth(tft, pwrLabel);
        tinyText(tft, pwrLabel, PWR_X + (BTN_SQ_W - plw) / 2, PWR_Y + (BTN_SQ_H - 8) / 2 + 2,
                  COL_RED, COL_INPUTBG);
    }

    // Bottom-left: Location (ZIP) entry
    {
        tft.fillRect(REFRESH_X, REFRESH_Y, BTN_SQ_W, BTN_SQ_H, COL_INPUTBG);
        tft.drawRect(REFRESH_X, REFRESH_Y, BTN_SQ_W, BTN_SQ_H, g_themeColor);
        int rlw = tinyWidth(tft, "Z I P");
        tinyText(tft, "Z I P", REFRESH_X + (BTN_SQ_W - rlw) / 2,
                 REFRESH_Y + (BTN_SQ_H - 8) / 2 + 2, g_themeColor, COL_INPUTBG);
    }

    // Bottom-right: Auto Reboot toggle
    {
        autoRebootLoad();
        uint16_t rstBorder = s_autoReboot ? g_themeColor : COL_THEME_DIM;
        uint16_t rstText   = s_autoReboot ? g_themeColor : COL_THEME_DIM;
        tft.fillRect(LOC_X, LOC_Y, BTN_SQ_W, BTN_SQ_H, COL_INPUTBG);
        tft.drawRect(LOC_X, LOC_Y, BTN_SQ_W, BTN_SQ_H, rstBorder);
        const char *rstLabel = "A U T O";
        int rlw2 = tinyWidth(tft, rstLabel);
        tinyText(tft, rstLabel, LOC_X + (BTN_SQ_W - rlw2) / 2, LOC_Y + (BTN_SQ_H - 8) / 2 + 2,
                  rstText, COL_INPUTBG);
    }

    // Divider 1
    // ── Section 2: Brightness ─────────────────────────────────────────────────
    signText(tft, "BRIGHTNESS", SEC2_X, BRI_LABEL_Y - 6, SIGN_SM, g_themeColor, COL_BG);

    int activeBri = brightnessGetLevel();
    for (int i = 0; i < BRI_LEVELS; i++) {
        int bx = SEC2_X + i * (BRI_BTN_W + 3);
        int by = BRI_BTN_Y0;
        tft.fillRect(bx, by, BRI_BTN_W, BRI_BTN_H, COL_INPUTBG);
        if (i == activeBri) {
            tft.drawRect(bx - 1, by - 1, BRI_BTN_W + 2, BRI_BTN_H + 2, g_themeColor);
            tft.setTextColor(g_themeColor, COL_INPUTBG);
        } else {
        tft.drawRect(bx, by, BRI_BTN_W, BRI_BTN_H, COL_THEME_DIM);
        tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
        }
        int tw = signWidthTracked(tft, s_briLabels[i], SIGN_XS, 2);
        signTextTracked(tft, s_briLabels[i], bx + (BRI_BTN_W - tw) / 2, by + 3,
                        SIGN_XS, 2,
                        i == activeBri ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
    }

    // ── Section 2: Rotate ─────────────────────────────────────────────────────
    autoRotLoad();
    signText(tft, "ROTATE", SEC2_X, ROT_LABEL_Y - 4, SIGN_SM, g_themeColor, COL_BG);

    for (int i = 0; i < ROT_BTN_COUNT; i++) {
        int bx = SEC2_X + i * (ROT_BTN_W + 3);
        int by = ROT_BTN_Y0;
        tft.fillRect(bx, by, ROT_BTN_W, ROT_BTN_H, COL_INPUTBG);
        if (i == s_autoRotSel) {
            tft.drawRect(bx - 1, by - 1, ROT_BTN_W + 2, ROT_BTN_H + 2, g_themeColor);
            tft.setTextColor(g_themeColor, COL_INPUTBG);
        } else {
        tft.drawRect(bx, by, ROT_BTN_W, ROT_BTN_H, COL_THEME_DIM);
        tft.setTextColor(COL_THEME_DIM, COL_INPUTBG);
        }
        int tw = signWidthTracked(tft, s_rotLabels[i], SIGN_XS, 2);
        signTextTracked(tft, s_rotLabels[i], bx + (ROT_BTN_W - tw) / 2, by + 3,
                        SIGN_XS, 2,
                        i == s_autoRotSel ? g_themeColor : COL_THEME_DIM, COL_INPUTBG);
    }

    // ── Section 2: Page Rotation checkboxes (2 rows × 7, last cell reserved) ──
    pageMaskLoad();
    favMaskLoad();
    signText(tft, "PAGE ROTATION", SEC2_X, PAGE_LABEL_Y - 4, SIGN_SM, g_themeColor, COL_BG);

    for (int i = 0; i < PAGE_GRID; i++) {
        int col = i % PAGE_COLS;
        int row = i / PAGE_COLS;
        int bx  = SEC2_X + col * (PAGE_BTN_W + PAGE_GAP);
        int by  = PAGE_BTN_Y0 + row * (PAGE_BTN_H + PAGE_ROW_GAP);
        int bw  = PAGE_BTN_W;
        bool enabled = i < PAGE_COUNT && ((s_pageMask >> i) & 1);
        bool favorite = enabled && ((s_favMask >> i) & 1);

        tft.fillRect(bx, by, bw, PAGE_BTN_H, COL_INPUTBG);
            tft.drawRect(bx, by, bw, PAGE_BTN_H, enabled ? g_themeColor : COL_THEME_DIM);

        const int chkSize = 10;
        int chkX = bx + 3;
        int chkY = by + (PAGE_BTN_H - chkSize) / 2;
            tft.drawRect(chkX, chkY, chkSize, chkSize, enabled ? g_themeColor : COL_THEME_DIM);
        if (enabled) {
            uint16_t fill = favorite ? COL_AMBER : g_themeColor;
            tft.fillRect(chkX + 2, chkY + 2, chkSize - 4, chkSize - 4, fill);
        }

        char numBuf[3];
        snprintf(numBuf, sizeof(numBuf), "%d", i + 1);
        int numW = tinyWidth(tft, numBuf);
        tinyText(tft, numBuf, bx + bw - numW - 4, by + (PAGE_BTN_H - 8) / 2,
                  favorite ? COL_AMBER : (enabled ? COL_WHITE : COL_THEME_DIM), COL_INPUTBG);
    }

    // ── Section 3: Theme Color (bottom) ───────────────────────────────────────
    signText(tft, "THEME COLOR", SEC2_X, THEME_LABEL_Y - 4, SIGN_SM, g_themeColor, COL_BG);

    int activeTheme = themeColorGetIdx();
    for (int i = 0; i < THEME_COUNT; i++) {
        int sx = SEC2_X + i * (SWATCH_W + SWATCH_PAD);
        tft.fillRect(sx, SWATCH_Y0, SWATCH_W, SWATCH_H, g_themes[i].color);
        if (i == activeTheme)
            tft.drawRect(sx - 2, SWATCH_Y0 - 2, SWATCH_W + 4, SWATCH_H + 4, COL_WHITE);
    }
}

// ── Tap handling ──────────────────────────────────────────────────────────────
bool screenSettingsTap(TFT_eSPI &tft, int16_t tx, int16_t ty) {
    if (s_zipMode) return zipTap(tft, tx, ty);
    // E-Ink toggle (top-left)
    if (tx >= EINK_X && tx < EINK_X + BTN_SQ_W &&
        ty >= EINK_Y && ty < EINK_Y + BTN_SQ_H) {
        invertSet(!invertGet());
        return true;
    }

    // Power Off (top-right) — one tap, no confirmation.  Waking is a single
    // tap too, so a mistaken power-off costs a couple of seconds, not a trip
    // to the board's reset switch.
    if (tx >= PWR_X && tx < PWR_X + BTN_SQ_W &&
        ty >= PWR_Y && ty < PWR_Y + BTN_SQ_H) {
        tft.fillScreen(COL_BG);
    signCenter(tft, "Shutting down...", SCREEN_W / 2, 110, SIGN_MD, g_themeColor, COL_BG);
        delay(500);
        // main.cpp owns the sleep: panel sleep-in, backlight hold, the
        // touch-IRQ pull-up and the EXT0 wake source.  It polls this flag.
        s_pwrOffRequested = true;
        return true;
    }

    // Location entry (bottom-left; used to be Refresh Weather). The top-bar
    // tap already forces a refresh and a triple-tap reboots, so this button
    // opens the ZIP keypad instead.
    if (tx >= REFRESH_X && tx < REFRESH_X + BTN_SQ_W &&
        ty >= REFRESH_Y && ty < REFRESH_Y + BTN_SQ_H) {
        s_zipMode = true;
        s_zipLen = 0;
        s_zip[0] = '\0';
        s_zipMsg[0] = '\0';
        return true;
    }

    // Auto Reboot toggle (bottom-right)
    if (tx >= LOC_X && tx < LOC_X + BTN_SQ_W &&
        ty >= LOC_Y && ty < LOC_Y + BTN_SQ_H) {
        autoRebootLoad();
        s_autoReboot = !s_autoReboot;
        autoRebootSave();
        return true;
    }

    // Sleep timer buttons
    slpCacheLoad();
    for (int i = 0; i < SLP_COUNT; i++) {
        int bx = SEC2_X + i * (SLP_BTN_W + SLP_GAP);
        int bw = (i == SLP_COUNT - 1) ? SLP_LAST_W : SLP_BTN_W;
        if (tx >= bx && tx < bx + bw &&
            ty >= SLP_BTN_Y0 && ty < SLP_BTN_Y0 + SLP_BTN_H) {
            s_slpTimer = i;
            slpCacheSave();
            return true;
        }
    }

    // Schedule row buttons
    schedLoad();
    {
        int by = SCHED_BTN_Y;
        // Button 1: SCHED toggle
        if (tx >= s_schedX1 && tx < s_schedX1 + s_schedW &&
            ty >= by && ty < by + SLP_BTN_H) {
            s_schedEnabled = !s_schedEnabled;
            schedSave();
            return true;
        }
        // Button 2: Sleep time cycle
        if (tx >= s_schedX2 && tx < s_schedX2 + s_sleepW &&
            ty >= by && ty < by + SLP_BTN_H) {
            s_sleepHourIdx = (s_sleepHourIdx + 1) % SCHED_COUNT;
            schedSave();
            return true;
        }
        // Button 3: Wake time cycle
        if (tx >= s_schedX3 && tx < s_schedX3 + s_wakeW &&
            ty >= by && ty < by + SLP_BTN_H) {
            s_wakeHourIdx = (s_wakeHourIdx + 1) % WAKE_COUNT;
            schedSave();
            return true;
        }
    }

    // Brightness
    for (int i = 0; i < BRI_LEVELS; i++) {
        int bx = SEC2_X + i * (BRI_BTN_W + 3);
        if (tx >= bx && tx < bx + BRI_BTN_W &&
            ty >= BRI_BTN_Y0 && ty < BRI_BTN_Y0 + BRI_BTN_H) {
            brightnessSetLevel(i);
            return true;
        }
    }

    // Auto-rotate
    autoRotLoad();
    for (int i = 0; i < ROT_BTN_COUNT; i++) {
        int bx = SEC2_X + i * (ROT_BTN_W + 3);
        if (tx >= bx && tx < bx + ROT_BTN_W &&
            ty >= ROT_BTN_Y0 && ty < ROT_BTN_Y0 + ROT_BTN_H) {
            s_autoRotSel = i;
            nvsPutInt("arot_sel", i);
            return true;
        }
    }

    // Page rotation checkboxes
    pageMaskLoad();
    favMaskLoad();
    for (int i = 0; i < PAGE_COUNT; i++) {
        int col = i % PAGE_COLS;
        int row = i / PAGE_COLS;
        int bx = SEC2_X + col * (PAGE_BTN_W + PAGE_GAP);
        int by = PAGE_BTN_Y0 + row * (PAGE_BTN_H + PAGE_ROW_GAP);
        int bw = PAGE_BTN_W;
        if (tx >= bx && tx < bx + bw &&
            ty >= by && ty < by + PAGE_BTN_H) {

            // Double-tap: same box within 500ms → toggle favorite
            if (s_lastTapPage == i && (millis() - s_lastTapMs) < 500) {
                s_favMask ^= (1 << i);
                favMaskSave();
                s_lastTapPage = -1;   // reset — prevent triple-tap
                return true;
            }

            // Single tap: toggle enable
            s_pageMask ^= (1 << i);
            if (s_pageMask == 0) s_pageMask = (1 << i);
            // Disabling a page also clears its favorite flag
            if (!((s_pageMask >> i) & 1)) {
                s_favMask &= ~(1u << i);
                favMaskSave();
            }
            pageMaskSave();
            s_lastTapPage = i;
            s_lastTapMs   = millis();
            return true;
        }
    }

    // Theme swatches
    for (int i = 0; i < THEME_COUNT; i++) {
        int sx = SEC2_X + i * (SWATCH_W + SWATCH_PAD);
        if (tx >= sx && tx < sx + SWATCH_W &&
            ty >= SWATCH_Y0 && ty < SWATCH_Y0 + SWATCH_H) {
            themeColorSet(i);
            return true;
        }
    }

    return false;
}

bool screenSettingsRefreshTapped() {
    if (s_refreshRequested) {
        s_refreshRequested = false;
        return true;
    }
    return false;
}

bool screenSettingsPowerOffTapped() {
    if (s_pwrOffRequested) {
        s_pwrOffRequested = false;
        return true;
    }
    return false;
}

int screenSettingsGetSleepTimerSecs() {
    int idx = nvsGetInt("slp_timer", 0);
    if (idx < 0 || idx >= SLP_COUNT) return 0;
    return (int)s_slpSecs[idx];
}

bool screenSettingsGetScheduleEnabled() {
    schedLoad();
    return s_schedEnabled;
}

int screenSettingsGetSleepHour() {
    schedLoad();
    return s_sleepHours[s_sleepHourIdx];   // 0-23
}

int screenSettingsGetWakeHour() {
    schedLoad();
    return s_wakeHours[s_wakeHourIdx];     // 0-23
}

bool screenSettingsGetAutoRotate() {
    autoRotLoad();
    return s_autoRotSel > 0;
}

uint32_t screenSettingsGetAutoRotateMs() {
    autoRotLoad();
    return s_rotMs[s_autoRotSel];
}

bool screenSettingsGetAutoReboot() {
    autoRebootLoad();
    return s_autoReboot;
}
