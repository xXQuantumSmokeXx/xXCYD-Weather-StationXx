# UI audit — driver, "vibrancy", and where the polish actually is

**Date:** 2026-12-13 · **Audited:** `v1.6.0-7-gc9971e5` (clean tree) · **Author:** Deep

**Status 2026-12-14 (v1.6.3):** superseded in one respect — the UI now uses Orbitron SemiBold
(SIL OFL) for all text at 8/10/12/15/24 px, generated as VLW fonts with `scripts/gen_vlw.py`, and
procedural seven-segment digits (`src/ui/sevenseg.cpp`) for the big readouts. The driver verdict
and the vibrancy levers below still stand; the font plan (bitmap body text, replace font 7 with an
AA face) was overtaken by preference testing on the panel.

Written for a question that comes up on every CYD project eventually: *the UI looks fine, some
details bother me, would switching to something else (LVGL?) make it more vibrant?*

---

## Verdict

1. **The driver is TFT_eSPI 2.5.43, not LVGL.** Hand-drawn immediate-mode UI: 15 pages, ~180 KB
   of screen code, every position an absolute pixel constant. There is no widget tree, no
   framebuffer, no layout engine.
2. **A driver/toolkit swap will not make this UI more vibrant.** Vibrancy on a 2.8" 65 k-color
   ILI9341 comes from antialiasing, palette discipline, hierarchy and backlight — all four are
   available in TFT_eSPI today. LVGL is a *toolkit* (layout, widgets, transitions); it is not a
   better renderer, and it costs the one resource this firmware has least of.
3. **The polish is worth doing in place**, in roughly this order: antialiased numerals →
   two-level accent palette → antialiased shapes/rounded chips → gradients in the charts.
   Those are the four things that separate "fine" from "vibrant" in the screenshots.
4. **If you ever do switch, LovyanGFX is the one that pays** — same immediate-mode architecture,
   DMA on a plain ESP32, built-in antialiased fonts, and it still has the Font7 7-segment look
   if you want to keep it. LVGL only makes sense as a v2 rewrite with a measured RAM budget.

---

## What is actually running

| | |
|---|---|
| Display driver | TFT_eSPI 2.5.43 (`bodmer/TFT_eSPI`), ILI9341, 320×240 landscape |
| Bus | SPI @ 27 MHz (`SPI_FREQUENCY`), RGB565, no DMA |
| Touch | XPT2046 on VSPI (separate pins/bus from the display), polled at ~50 Hz |
| Rendering model | Immediate-mode: each page paints the panel top-to-bottom, no backbuffer |
| Sprites | One only, capture build only: 320×240×8bpp = 76,800 B |
| Fonts | TFT_eSPI bitmap fonts 1 (8 px), 2 (16 px), 4 (26 px), 7 (48 px 7-seg) |
| Page count | 15 (`main.cpp` `redrawTo` switch, `src/ui/screens/*.cpp`) |
| Theme | One runtime accent (`g_themeColor`, 9 presets) + white + 8 semantic colors; black bg; full invert mode |
| Flash | `firmware.bin` ~1,137 KB of a 2,097,152 B app partition (54 %) |
| Static DRAM | `.dram0.data` 27,504 + `.dram0.bss` 35,208 = **62,712 B of 327,680 B (19 %)** |
| Heap | ~265 KiB free at boot, before WiFi/lwIP; one 24 KiB fetch-worker stack |
| Runtime restarts | 5-hour `ESP.restart()` to defuse heap fragmentation (toggleable in SETTINGS) |

Consequences worth naming, because they bound every option below:

- **A full-screen frame costs ~45 ms of SPI before any command overhead.** That is the hard
  ceiling on animation, whatever library draws it.
- **A 16 bpp full-screen framebuffer is impossible** (153,600 B in one allocation). The 8 bpp
  capture sprite (76,800 B) fits *only* before the boot fetches — not because total RAM runs out,
  but because the largest free block is ~65 KB afterwards. Fragmentation, not capacity, is the
  binding constraint.
- **The HTTPS fetches live in the same heap as the UI.** The Worker proxying exists partly so the
  device never holds a large JSON response (the `/cme` 55 KB → ~100 B change). Any permanent
  UI-side allocation competes with the contiguous block a TLS handshake needs.

---

## Why LVGL would not make it more vibrant

Three independent reasons, any one of which is enough:

**1. The panel sets the ceiling, not the library.** 65,536 colors, ~60 % NTSC gamut, fixed
backlight. LVGL renders into the same RGB565 pixels over the same 27 MHz SPI. It cannot make the
cyan brighter — only the *shape* of the cyan can improve: antialiased glyph edges, antialiased
circles/arcs, and gradients. TFT_eSPI already ships all three (`SMOOTH_FONT` + VLW fonts,
`drawSmoothArc` / `fillSmoothCircle`, `fillRectHGradient` / `fillSmoothRoundRect`) and this
project currently uses **none** of them. The gap is unused capability, not a missing library.

**2. RAM is tight but not fatal — and that cuts both ways.** LVGL needs a draw buffer at least
1/10 of the screen (320×24×2 = 15.4 KB), plus 20–35 KB of objects/styles/heap for a page of UI,
plus a task stack: 40–55 KB permanent out of ~265 KB free at boot. That probably fits. The catch
is that it sits in the same heap as `WiFiClientSecure`, whose handshake needs one contiguous
chunk, and after the boot prefetch burst the largest free block is already down to ~65 KB. The
failure mode is nasty and late: not a crash at hello-world, but a fetch that starts failing after
the device has been up for two hours. A two-page spike would settle it — but note this board has
no PSRAM and already pays a 5-hour restart tax for fragmentation.

**3. Rewrite cost, and you'd be trading down.** All 15 pages are composed for 320×240 by hand —
margins that line up, a 7-segment numeral that fits exactly between the condition line and the
HI/LO pair, the Kp bars, the map. Porting means re-deriving every one of those compositions in a
layout engine, then re-tuning them anyway. Meanwhile you'd lose nothing: there is no interaction
here that needs widgets (no scrollables, no inputs, no lists). The UI is 15 static dashboards
whose only state is "which page".

What LVGL *would* genuinely buy: reusable components, a scrollable list widget, declarative
layout, transitions, and a path to a bigger screen (the planned Sentinel port). That is a
maintainability argument for v2, not a vibrancy argument for v1.6.x. If the port to a larger
board is real, the order should be: new board with PSRAM first, LVGL second — not LVGL on this
one.

## If you want to switch anything: LovyanGFX

- Same architecture as today (immediate mode, absolute coordinates) — the screen code survives
  nearly intact. It is a *driver* swap, not a toolkit swap.
- **DMA on plain ESP32.** TFT_eSPI doesn't DMA on this chip; LovyanGFX does. Big fills and image
  pushes get several times faster, which is what a "wipe" or an animated bar would need.
- **Built-in antialiased fonts** (DejaVu etc.) and `fonts::Font7` so the 7-segment numerals can
  stay if you want them. Also `setFont` + `textdatum`, which is the ergonomic win over
  `setTextFont(7); setCursor(x,y)`.
- Cost: a pin/bus config block replacing the `build_flags` setup, touch re-integration (it is on
  its own bus, so that part is easy), and ~30–50 call sites to retune (`drawString` datums,
  gradients, sprite calls). `src/config/config.h` even carries a leftover comment about LovyanGFX
  remapping VSPI, so this code has an ancestor that used it — that's a small migration risk signal,
  not a big one.
- Verdict: worthwhile *if* redraw speed or animation becomes a goal. Not worth it for looks alone.

---

## Where the vibrancy actually is (ranked by impact per hour)

### 1. Antialiased numerals — biggest single jump

Font 7 is a 48 px 1-bit 7-segment bitmap. It is the loudest "hobby device" signal in the UI, and
it is used for every hero number (NOW temp/HI/LO, HOURLY temps, 5-DAY temps, SOLAR Kp). A VLW
smooth font at ~44 px, tabular figures, renders with 4-bit alpha edges and reads as a modern
instrument instead of an alarm clock. `SMOOTH_FONT` is **already compiled in** and unused, so the
runtime support is paid for.

- Cost: one VLW font as a generated `.h` (~20–35 KB flash; ~930 KB free in the partition),
  drawn straight from PROGMEM — no RAM cost, no SPIFFS image to maintain.
- Risk: LOW, but every call site needs re-anchoring (VLW `drawString` is baseline-relative and
  `textWidth` changes), so do one screen at a time and check with the capture build.
- Keep font 7 available behind a `#define` if you want to A/B it — the screenshots are cheap to
  produce, so this is the one change where you can literally look at both before deciding.

### 2. Two-level accent palette — cheapest

Right now the accent color does every job: labels, rules, borders, icons, units, page dots. That
flattens dense pages (SOLAR, SETTINGS) into "cyan things on black". Add one derived tone —
`COL_LINE = ((theme >> 1) & 0x7BEF)` — and use it for rules, frames, dividers and inactive chips
only. Three visual levels (white value > accent label > dim structure) is most of what makes a
dark dashboard look designed.

- Cost: ~10 lines in `theme.h`/`theme_color.cpp` + a pass over `drawFastHLine`/`drawRect` calls.
- Constraint respected: the 2026-10-22 rule is about **text** (never dim text) — this dims
  structure only.
- Risk: NONE. Reversible by one `#define`.

### 3. Antialiased shapes and rounded chips

The moon disk is a 1 px `drawCircle` outline; SETTINGS buttons and page checkboxes are square
1 px rects. `drawSmoothCircle` / `drawSmoothArc` / `fillSmoothRoundRect` are one-line swaps and
remove the last of the "1998" texture. This is also where a small gauge or ring could go (UV
index, Kp, battery) without any new library.

- Cost: a few call-site swaps per screen.
- Risk: LOW (watch: `drawSmoothArc` is slower; fine for a handful per frame, not per row).

### 4. Gradient fills in the charts

SOLAR's 24 h Kp bars are flat rectangles on a flat background with no axis, no baseline label and
no scale. Two stops (`fillRectHGradient` / vertical gradient), a baseline rule, and the peak
annotated in amber turns that panel from "bars" into "a chart" — and it's the page with the most
visual headroom.

- Cost: one screen, ~30 lines. Risk: NONE.
- Same treatment applies to the OUTAGES sparkline and the MAP legend chips.

### 5. Backlight — the free one

`brightnessInit()` defaults to level 0 = **AUTO**, which maps the LDR to **60…255**. In a dim
room the panel sits at 23 % duty. If the device ever looks dull to you, that is the first thing to
check: pin MED/HIGH/MAX in SETTINGS before changing a line of code. (AUTO dimming is presumably
deliberate for a bedside/desk device; just be aware the floor is low.)

### 6. Layout robustness (not vibrancy, but it will bite)

Hero numerals are placed at fixed x with the `°F` unit and trend arrow appended from
`textWidth()`, and the moon column starts at x≈253. Three-character numerals — `-12`, `102` —
push the arrow into that column. Arithmetic from the constants says `-12°F` collides; I have not
rendered it on the panel. Worth one capture at a forecast of -12 to be sure, plus a
`textWidth`-based clamp if it does.

---

## Audit findings (small, concrete, cheap)

- **Dead code:** `LOAD_FONT6` and `LOAD_FONT8` were compiled but never used (2.5 KB of flash);
  `drawStat()` and `drawPrecipChip()` in `widgets.cpp` were never called, and `drawDivider()` had
  exactly one caller; `g_spriteCapture` was declared, consumed by three `? FONT_LG : 7` ternaries,
  and **never set true** — a dead conditional that always picked font 7.
- **No `startWrite()`/`endWrite()` batching.** Every primitive is its own SPI transaction with
  CS flapping in between. Wrapping `redrawTo()` (and the settings/gauge partial redraws) in one
  transaction costs ~10 lines, cuts the exposed clear-then-draw window on page changes, and makes
  a larger SPI frequency actually pay off. This is the cheapest perceived-speed fix available.
- **27 MHz is conservative.** The display has its own bus (touch is on VSPI, SD only at boot), so
  there is no contention reason for it. ILI9341 CYDs commonly run 40 MHz. README already tells
  users how to drop to 20 MHz if a board glitches — bench-test 40 per board and keep 27 as the
  fallback.
- **`COL_DIM` (neutral grey) does the "inactive/structural" job everywhere** — page dots, splash
  text, disabled settings controls, chart tracks. So the *concept* of a dim level already exists;
  what's missing is a themed one. That makes the palette work in item 2 a widening, not a new
  idea — and it is why the tinted rules read as "the same UI, with depth" rather than a re-skin.
- **Capture caveat:** gallery PNGs are RGB332 over serial (`S` command), so they show structure
  faithfully but approximate color to 3-3-2 bits — don't judge a palette change on a capture
  alone if it only differs by a few LSBs, and expect dim rules like `COL_DIM` to collapse toward
  black in the image while staying visible on the panel.

---

## Suggested order of work (1–2 done, see Status below)

1. `startWrite`/`endWrite` batching + dead-code removal (no visual change, makes everything after
   it feel faster). Ship as a patch release.
2. Two-level accent palette + AA shapes. Small, reversible, visible on every page.
3. VLW numerals, one screen at a time (NOW first, then HOURLY/5-DAY, then SOLAR). Capture-compare
   at each step.
4. SOLAR chart rework, then the numeral-overflow clamp.
5. Only then decide: stay, LovyanGFX, or a v2 toolkit on a PSRAM board.

Nothing in steps 1–4 needs a library switch, and none of it risks the fetch/heap behaviour the
device depends on.

---

## Status — 2026-12-13: steps 1 and 2 applied, flashed, and looked at

Done in this pass (18 files, +45/−68 lines, both envs build clean; 1-USB flashed and captured):

- **Batching:** `redraw()` wraps the page in `tft.startWrite()` / `endWrite()` — one SPI
  transaction per frame instead of one per primitive.
- **Palette:** new `COL_THEME_DIM` (accent at ~half brightness, grey when inverted) applied to
  structural lines only: the NOW divider and its two rules, HOURLY column + row separators, 5-DAY
  day separators, the AEWS divider, SOLAR's bar tracks, both map legend rules, the OUTAGES
  divider. The rules that frame a page (top/bottom bar, the header rule under a page title) stay
  full strength.
- **AA:** the moon outline is now `drawSmoothCircle`. Page-indicator dots became round
  (`fillCircle`/`drawCircle`) — deliberately *not* the smooth variants, because TFT_eSPI's smooth
  primitives end the SPI transaction themselves and would have broken the batching above.
- **Dead code:** fonts 6/8 dropped from `platformio.ini` and `User_Setup.h` (−2.5 KB flash),
  `drawStat`/`drawPrecipChip`/`drawDivider` removed, `g_spriteCapture` removed, the three
  `? FONT_LG : 7` ternaries now use `FONT_NUM`.
- **Found while flashing:** `merge_bin.py` printed a `→`. PlatformIO re-echoes subprocess output
  through the console code page, so on this cp1252 console the print raised `UnicodeEncodeError`,
  which killed the SCons node *after* the merged bin was written but *before* the upload target
  ran — `pio run -t upload` printed SUCCESS and uploaded nothing. Output is ASCII now, with a note
  in the docstring. (Same class of bug the BLE project hit on 2026-10-24.)

Verified on the 1-USB board: release build boots to READY and fetches; capture build grabs
NOW / HOURLY / SOLAR / SETTINGS with no drawing artefacts; the release image is back on the panel.
**Not** verified: the 2-USB image (built, not flashed), and no timing measurement — the batching
gain is expected, not measured. Captures live in `.dsh-tmp/*_new.png` (untracked).

---

## Status — 2026-12-13 (later): item 1 (AA numerals) done, plus bloom and the chart

The biggest item on the list turned out to be as cheap as hoped once the font was generated
rather than exported by hand.

- **`scripts/gen_vlw.py`** writes a TFT_eSPI VLW smooth font straight from a TrueType face (the
  format is undocumented upstream — the generator follows the loader in
  `Extensions/Smooth_font.cpp`). Ascent/descent come from the ink box, not the line metrics, so
  `setCursor(x, y); print(s)` puts the digits exactly where the bitmap font did.
- **Two faces, both Bahnschrift Condensed** (DIN 1451 — the instrument-panel alphabet):
  `num_hero` at 49 px of ink / 27 px advance, matching font 7 exactly, and `num_mid` at 26 px of
  ink for the columns. 14 KB + 4.5 KB of flash, no RAM.
- Used on NOW (temperature, HI, LO), SOLAR (Kp), AEWS (level), HOURLY and 5-DAY (temps).
  TFT_eSPI renders a smooth font for **all** text while it is loaded, so each block is bracketed
  by `heroNumBegin`/`heroNumEnd` (and it ends the surrounding SPI batch — accepted).
- **Degree sign:** TFT_eSPI's 26 px bitmap font has no `0xB0` glyph — the old `"%d\xB0"` strings
  had been printing a silently blank unit since forever. Now drawn as a 5 px ring.
- **Bloom-lite:** `heroNumDraw(..., glow)` lays four 1 px copies in `COL_THEME_DIM` under the
  glyphs. On a 48 px numeral it reads as a soft accent fringe — real bloom needs a framebuffer
  and a blur pass, which this board cannot hold, so this is the ceiling for the effect.
- **SOLAR chart:** baseline rule, vertical gradient bars (bright top → dark at the baseline),
  amber cap + amber value on the peak column.
- **3-character numerals** (`-12`, `102`) are clamped 13 px left of the moon column.
- **SPI 40 MHz on the 1-USB env** (2-USB stays at 27 until it is bench-tested). Clean at 40 on
  this board.

Build after all of it: flash 55.2 % (1,156,905 B), static DRAM 19.1 % (62,712 B).
Release build flashed and booted to READY; 2-USB image rebuilt but not flashed.

---

## Typography: a third face? (open question, 2026-12-13)

With the numerals done, the bitmap faces (1 / 2 / 4) are the odd ones out — the same page can now
show Bahnschrift digits next to an 8 px pixel font. Prototyped the obvious next step:

- `text_md` — Bahnschrift Condensed, 16 px, full ASCII + degree, 8.7 KB.
- Applied to the top bar, bottom bar (both the full draw and the per-minute clock patch) and the
  ALMANAC page, which is 100 % 16 px text and therefore the cleanest comparison.

The result argues for finishing the job rather than stopping at the numerals: ALMANAC goes from
"pixel font with elegant numbers" to a page that looks designed. What is left inconsistent after
that is the **8 px** family (`FONT_SM`) — section labels like `SLEEP TIMER`, `UV INDEX`, and the
small print in NEWS/OUTAGES. Bitmap is arguably *better* at 8 px than an anti-aliased face of the
same size (1 px stems go grey), so the choice there is: leave 8 px alone, or move it up to ~11 px
AA and accept a row-height pass.

Known risk for the full rollout: every hand-placed layout was tuned to the bitmap font's widths.
The top bar (city/time collision guard), NEWS (character wrapping), SETTINGS (fixed-width buttons
with centred labels) and the map legends are the ones to re-capture after each screen.

---

## Found while flashing (2026-12-13): the late-WiFi zombie boot

Twice in a row the board came up showing `No weather data / Er:0 Loc:0 Wifi:1` with a 1970 clock,
and stayed there until reset. Cause: `connectWifi()` gives up after 12 s, and the *entire* boot
block that fetches the location, starts NTP and prefetches data is inside `if (s_wifiOk)`. When
the router is slow to re-associate after a reset, that block never runs; `loop()` later notices
the link and sets `s_wifiOk = true`, so the UI reports WiFi but has no location and no clock. The
NOW screen only requests weather once it has a timestamp, so nothing ever retries.

Fixed with a one-shot catch-up in `loop()`: when WiFi is up and `g_location.valid` is still false
(boot's `ensureLocation()` always leaves it true, so this only fires on the zombie path), fetch
location, apply the fallback city, start NTP and kick the weather fetch. Logs
`[WIFI] link came up after boot - catching up location/time`.

Not reproduced on demand (needs a slow association), but the normal path is verified unchanged:
full prefetch, READY, no recovery log.

---

## Status — 2026-12-13 (final): the 16 px rollout is done

Every 16 px string on every page is now the AA face, plus the five 26 px headlines. Four generated
fonts in `src/fonts/` (`gen_vlw.py`), about 72 KB of flash together:

| face | size | glyphs | use |
|---|---|---|---|
| `num_hero` | 49 px ink | digits `. - +` | NOW temp / HI / LO, SOLAR Kp, AEWS level |
| `num_mid` | 26 px ink | digits `. - +` | HOURLY + 5-DAY temperatures (with drawn degree ring) |
| `text_md` | 16 px | ASCII + `°` | all body text, both bars |
| `text_lg` | 30 px ink | ASCII + `°` | FIRETEAM readiness/AQI, AEWS `/5` and status |

Helpers in `widgets.cpp`: `bodyText` / `bodyTextCenter` / `bodyWidth` (one-shot, load-draw-unload),
`textBodyBegin` / `textBodyEnd` + `bodyY` for multi-run blocks that must share a cursor line, and
`bodyLarge*` for the headline face.

Pitfalls worth keeping:

- **No manual vertical offset.** A VLW face's ascent is its tallest ink (14 px for ASCII, 30 px for
  the headline face), so digits already land ~3-4 px below the cursor — exactly where the bitmap
  font put them. The first attempt added another 3 px and pushed SOLAR's values onto the next
  row's label. `BODY_DY` is 0.
- **NEWS needed a new line pitch.** The list was 16 px with a 12 px baseline pitch, which only
  worked because the bitmap font had no gap; the AA face's descenders overlapped. Two-line items
  now sit at +1 / +17 with `NEWS_ROW_H` 30 (six items per screen instead of eight).
- **AEWS** needed 3 px more clearance between the 26 px status word and the z-score; the divider
  below gives it back so the stat block stays where it was.
- **`widgets.h` now includes `theme.h`** — the `COL_BG` default argument needs it, and screens were
  including the two headers in either order.

Left as bitmap on purpose: the 8 px labels (`UV INDEX`, `SLEEP TIMER`, the NEWS small print). At
8 px a 1 px stem goes grey; the pixel font is more legible there. That is the next decision, not a
bug.

Build: flash 57.1 % (1,198,081 B of 2,097,152), static DRAM 19.1 % (62,712 B). Release flashed and
booted to READY with a full prefetch; 2-USB image rebuilt, not flashed. All 15 pages captured and
reviewed on the panel.

---

## Status — 2026-12-13 (page-by-page pass)

The user went through all 15 pages. Everything except icons, the SOLAR spacing and NEWS passed as
is. What changed:

- **Weather icons restyled** (`icons.cpp`). Solid fills read as stickers next to DIN type, so the
  body is now drawn at ~50 % of the accent with a full-brightness rim — the same two-level
  palette as the rest of the UI. Sun is a ring + rays instead of a filled disc, rain is slanted
  streaks, and the cloud silhouette was rebuilt as the union of three circles (per-column top
  edge) instead of three filled circles plus corner fills.
  *What did not work:* pure 1 px line art. At 16 px the cloud silhouette reads as a hat, and a
  dim-only fill reads as mud — both were captured and rejected before the half-bright version.
- **Wind glyph** (three tapered strokes) added left of the wind value on HOURLY and 5-DAY, with
  the icon + value centred as a group (`bodyWidth` for the text width).
- **SOLAR upper-right block** re-pitched from 25 px to 30 px rows starting 10 px down, and the
  divider extended to 88 px: the block now ends level with the divider instead of leaving a
  24 px void above the chart rule.
- **NEWS**: per-item dates removed. They cost a third of every headline's width and were the
  reason lines ended in "..". Headlines now use the full 304 px column. A normal-width face was
  tried for the page and rejected — it truncated *more*, not less.

Build: flash 57.1 % (1,198,369 B), DRAM 19.1 %. Release flashed, 2-USB rebuilt.

### Second pass on the feedback

- **Cloud rim.** The per-column outline only plotted the edge pixel, so on the steep parts of the
  curve consecutive columns differed by 2-3 px and the rim came out dotted — at arm's length that
  read as black specks at the ends of the cloud. Each column now draws a vertical run joining its
  edge to the previous column's, giving a continuous 1 px contour (and the fill starts at the edge
  instead of one below it).
- **Wind glyph** now takes `COL_THEME_DIM` on HOURLY and 5-DAY: tinted like the rest of the
  accent, while the "5mph" value stays neutral.
- **NEWS** centres its block when the list does not fill the column, instead of stacking
  everything under the header and leaving the slack at the bottom.

### Third pass: cloud silhouette + the 8 px family (in progress)

- **Cloud shape** — the lobes were the problem, not the outline. Left lobe lowered and pushed
  out, right lobe dropped further, so the silhouette now steps down twice instead of reading as a
  dome. Continuous rim kept.
- **8 px label face** (`text_sm`, Bahnschrift Condensed 10 px, 5.3 KB) with `smallText` /
  `smallTextCenter` / `smallWidth` / `smallBegin` / `smallEnd`, mirroring the body helpers. The
  label face is ~30 % narrower than the fixed 6x8 GLCD it replaces, so anything that packed rows
  with `textWidth` now measures with the new face (`smallBegin` … `fitText` … `smallEnd`).
- Converted so far: **NOW, 5-DAY, SOLAR, NEWS, FIRES**. Still on the bitmap font: **SETTINGS,
  AEWS, USGS, VOLCANOES, OUTAGES, MAP, WX MAP, FIRETEAM** — SETTINGS needs its button labels
  converted in the same pass as its section labels, since they inherit the font.

**10 px was too small** — regenerated the label face at 12 px (9 px of ink, still ~25 % narrower
than the GLCD it replaces). Label/value pairs needed 2 px more separation on NOW; everything else
in the converted pages took the size without moving. Wind glyphs went from the half-bright accent
to full theme colour. FIRE_ROW_H is still 14 px — rows are legible but dense; a 16 px pitch would
trade two rows for air.

### Fourth pass

- **Label face is 12 px** and every page now uses it except SETTINGS.
- **SETTINGS keeps a 10 px face** (`tinyText`/`tinyWidth`, same 7 px ink as the old GLCD): its
  rows are laid out on 8-10 px pitches, so the 12 px face overlapped the control rows. Caught on
  the first capture of that page.
- **Page headers** ("OPEN WILDFIRES: 18", "BREAKING NEWS", the "Updated hh:mm" stamps) are one
  style everywhere: 12 px, white, same baseline. 16 px was tried and overflowed the 22 px strip.
- **NEWS marquee was tried and removed.** One line per headline with a clipped scrolling band
  looked bad on the panel: only some rows move, and every repaint tears because there is no
  framebuffer. Back to static two-line headlines, no per-item dates, block centred. The lesson:
  don't animate on this display unless the animated area is tiny.
- **Cloud corners** were rounded twice (dome-arc taper, then quarter-arcs via `drawArc`); both
  left 1 px stray pixels at 16-24 px, so the shape is back to straight sides and a flat base.
