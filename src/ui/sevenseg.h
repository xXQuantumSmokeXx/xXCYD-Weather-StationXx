#pragma once
#include <TFT_eSPI.h>
#include <stdint.h>

// Seven-segment digits, drawn procedurally so the height can match whatever the
// page needs (TFT_eSPI's built-in font 7 is fixed at its own size and cannot
// scale). Supports 0-9, '-', ':', '.', '/'.
//
// `h` is the digit-box height in pixels. Width is h*58/100, a touch narrower
// than a classic 7-seg cell so three digits still fit next to the moon column.
// Returns the x advance consumed.

int  sevenSegWidth(int h, const char *s);
int  sevenSegDraw(TFT_eSPI &tft, const char *s, int x, int y, int h,
                  uint16_t fg, uint16_t bg);
// Same digits as lit tubes: `core` down the middle of each segment softening to
// `edge` at its outline (see colTubeEdge in theme.h).
int  sevenSegDrawTube(TFT_eSPI &tft, const char *s, int x, int y, int h,
                      uint16_t core, uint16_t edge);
// Centred digits + a 7 px degree ring in its own colour.
int  sevenSegDegree(TFT_eSPI &tft, const char *s, int cx, int y, int h,
                    uint16_t fg, uint16_t ring, uint16_t bg);
// Ink bounds relative to the string origin. A "1" only lights the right-hand
// segments, so centring the glyph box leaves it visibly off-centre.
int  sevenSegInkX0(int h, const char *s);
int  sevenSegInkX1(int h, const char *s);
