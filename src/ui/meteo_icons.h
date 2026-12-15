// Generated from Meteocons (c) Bas Milius, MIT licence.
// Do not edit by hand - regenerate from the masters with
// the generator script kept out of the tree.
#pragma once
#include <stdint.h>

enum MeteoIcon {
  M_CLEAR_DAY = 0,
  M_CLEAR_NIGHT = 1,
  M_PARTLY_CLOUDY_DAY = 2,
  M_PARTLY_CLOUDY_NIGHT = 3,
  M_CLOUDY = 4,
  M_FOG = 5,
  M_DRIZZLE = 6,
  M_RAIN = 7,
  M_SNOW = 8,
  M_THUNDERSTORMS = 9,
  M_PARTLY_CLOUDY_DAY_RAIN = 10,
  M_PARTLY_CLOUDY_NIGHT_RAIN = 11,
  M_COUNT = 12
};

enum MeteoSize { M_SIZE_48 = 0, M_SIZE_40 = 1, M_SIZE_32 = 2 };

struct MeteoImg { const uint16_t *px; const uint8_t *a; uint16_t w; };
extern const MeteoImg g_meteoIcons[M_COUNT][3];

