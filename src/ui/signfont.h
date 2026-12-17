#pragma once
#include <TFT_eSPI.h>
#include <stdint.h>

// Orbitron SemiBold, generated through scripts/gen_vlw.py.
// Two sizes: 10 px (labels) and 15 px (values / body).
//
//   signText       - whole string in the sign face
//   mixText        - digit runs in the seven-segment renderer, everything else
//                    in the sign face, baseline-aligned
//
// `size` is SIGN_XS (8), SIGN_SM (10), SIGN_BAR (12), SIGN_MD (15) or SIGN_LG (24).

enum { SIGN_XS = 8, SIGN_SM = 10, SIGN_BAR = 12, SIGN_MD = 15, SIGN_LG = 24 };

void signBegin(TFT_eSPI &tft, int size);
void signEnd(TFT_eSPI &tft);

int  signWidth(TFT_eSPI &tft, const char *s, int size);
int  signText(TFT_eSPI &tft, const char *s, int x, int y, int size,
              uint16_t fg, uint16_t bg);
void signCenter(TFT_eSPI &tft, const char *s, int cx, int y, int size,
                uint16_t fg, uint16_t bg);

// Letter-spaced variants (tracking in px between glyphs) for the tight
// SETTINGS button rows. Drawn glyph by glyph.
int  signWidthTracked(TFT_eSPI &tft, const char *s, int size, int track);
int  signTextTracked(TFT_eSPI &tft, const char *s, int x, int y, int size,
                     int track, uint16_t fg, uint16_t bg);

int  mixWidth(TFT_eSPI &tft, const char *s, int size);
int  mixText(TFT_eSPI &tft, const char *s, int x, int y, int size,
             uint16_t fg, uint16_t bg);
void mixCenter(TFT_eSPI &tft, const char *s, int cx, int y, int size,
               uint16_t fg, uint16_t bg);
