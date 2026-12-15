#pragma once
#include <TFT_eSPI.h>
#include "../modules/weather.h"

// Weather icons are Meteocons (Bas Milius, MIT) rendered to RGB565 + alpha
// bitmaps at 48 / 40 / 32 px (see src/ui/meteo_icons.cpp).
// `hour` selects a night variant for the icons that have one; omit it (or pass
// -1) to use the current local hour, which is what NOW wants.
void drawWeatherIcon(TFT_eSPI &tft, WxIcon icon, int cx, int cy, int r, uint16_t col,
                     int hour = -1);

// Small "moving air" glyph (kept for the hourly / 5-day columns).
void drawWindGlyph(TFT_eSPI &tft, int x, int cy, int w, uint16_t col);

inline void drawWmoIcon(TFT_eSPI &tft, int code, int cx, int cy, int r, uint16_t col,
                        int hour = -1) {
    drawWeatherIcon(tft, wmoIcon(code), cx, cy, r, col, hour);
}
