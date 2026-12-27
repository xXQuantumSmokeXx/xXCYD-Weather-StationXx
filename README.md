# xXCYD-Weather-StationXx

CYD tactical monitoring station — real-time weather, space weather, solar day almanac, US power outage tracking, volcano activity tracking, wildfire & earthquake tracking, CONUS situational and weather maps, breaking news, Apocalypse Early Warning System (business-jet anomaly detection), customizable display profiles, and Somnus intelligent power management — overnight scheduled deep sleep and a touch-to-wake power-off.

[![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-xXSmokeXx-FFDD00?logo=buymeacoffee&logoColor=black)](https://buymeacoffee.com/xXSmokeXx)

## Screens

<p align="center">
  <img src="ScreenShots/v1.6.9/BOOT.png" alt="SPLASH" />
</p>

| | | | |
|---|---|---|---|
| ![NOW](ScreenShots/v1.6.9/NOW.png) | ![HOURLY](ScreenShots/v1.6.9/HOURLY.png) | ![5-DAY](ScreenShots/v1.6.9/5-DAY.png) | ![SOLAR](ScreenShots/v1.6.9/SOLAR.png) |
| ![ALERTS](ScreenShots/v1.6.9/ALERTS.png) | ![AEWS](ScreenShots/v1.6.9/AEWS.png) | ![FIRES](ScreenShots/v1.6.9/FIRES.png) | ![USGS](ScreenShots/v1.6.9/USGS.png) |
| ![OUTAGES](ScreenShots/v1.6.9/OUTAGES.png) | ![VOLCANOES](ScreenShots/v1.6.9/VOLCANOES.png) | ![NEWS](ScreenShots/v1.6.9/NEWS.png) | ![ALMANAC](ScreenShots/v1.6.9/ALMANAC.png) |
| ![MAP](ScreenShots/v1.6.9/MAP.png) | ![WX MAP](ScreenShots/v1.6.9/WXMAP.png) | ![SETTINGS](ScreenShots/v1.6.9/SETTINGS.png) | ![ZIP keypad](ScreenShots/v1.6.9/ZIP.png) |

<!--
Screenshots: captures live in ScreenShots/<release>[-rN]/ - a new folder name every time the images change.
GitHub's image proxy caches by file path and ignores ?v= query strings, so an
image edited in place will keep rendering the old bytes - publish a new path
instead. Frame dumps are RGB332 (blue has 4 levels), so dim cyan reads green;
scripts/fix_capture_hue.py repairs that, and scripts/capture-cyd.ps1 does the
serial capture when pyserial is unavailable.
-->

### Features

**NOW screen:**
- Current temperature with HI/LO and dynamic feels-like (heat index when hot/humid, wind chill when cold/windy)
- Temperature trend arrow (rising/falling)
- Weather icon and condition text
- UV index, humidity, wind speed with cardinal direction, barometric pressure (hPa), visibility, dew point
- Moon phase: phase name, illuminated disk graphic, illumination %, and days to full moon
- Sunrise and sunset times

**HOURLY screen:**
- 12-hour hourly forecast — hour, weather icon, temperature, wind speed

**5-DAY screen:**
- 5-day forecast — day name, weather icon, high/low temps, wind speed, condition text

**SOLAR screen:**
- Kp index with numeric value, condition text, and color-coded severity
- Solar wind speed, Bz/Bt magnetic field components, plasma density, solar wind temperature
- X-ray flux class, flare class and peak time, CME speed and detection time
- Aurora visibility label
- 24-hour Kp history bar chart
- Auto-refreshes at the top of each hour; tap title bar for manual refresh


**ALERTS screen** (formerly FIRETEAM):
- 12-hour operational risk assessment for fire, storms, and heat
- LOW / ELEVATED / HIGH / CRITICAL readiness level with explainable conditions
- Actionable safety guidance for the highest forecast threat
- Official NWS alert status and severity override for the current location
- Forecast update time and highest-risk time window

**AEWS screen — Apocalypse Early Warning System:**
- Tracks business-jet activity anomalies via Kyle McDonald's [Apocalypse Early Warning System](https://ews.kylemcdonald.net/)
- Monitors ~31,000+ business jets worldwide against historical baselines — unusual spikes in private-jet traffic may indicate powerful people responding to an unreported crisis
- Color-coded emergency level (1–5, green → amber → red): z-score deviation from expected traffic for the current time/day
- Stats: jets currently airborne, total tracked aircraft, expected baseline, deviation from baseline
- Data via [Quantum-Meteor Worker](https://quantum-meteor.qsmoke.workers.dev/ews) — lightweight ~300-byte JSON extract from the full EWS dashboard
- 35-minute auto-refresh (EWS data updates every 30 min); tap title bar to force refresh
- Timestamps displayed in local time (UTC → local via IP geolocation offset)
- Credit: EWS project and data by [Kyle McDonald](https://github.com/kylemcdonald/ews)

**FIRES screen:**
- Dual-query WFIGS active wildfire events — fire name, state, acreage, cause, and containment %
- Primary query: active uncontained fires (newest 40), including new fires of 10+ acres with no containment figure yet. Secondary query: all fires ≥10k acres regardless of containment status (largest 30)
- Merged & deduplicated by IRWIN ID — catches large contained fires the active-only query would miss
- 40 entries, scrollable via swipe up/down (12 per page, 3.3 pages)
- Sorted newest-first; the open fires are exactly the ones the MAP page plots
- When fewer than 12 are open, the rest of the page is filled (below a hairline) with the most recent 100+ acre fires that are no longer open
- Tap title bar to force a refresh
- Prescribed burns automatically filtered out; auto-refreshes hourly
- State tag and acreage are white; the rest of the row stays theme-colored

**USGS screen:**
- USGS earthquake feed — M3.5+ events with magnitude, location, and time (UTC, 12-hour format)
- 36 entries, scrollable via swipe up/down (12 per page, exactly 3 pages)
- Magnitude color ramp: 3.5+ green, 4.0+ yellow-green, 5.0+ yellow, 6.0+ orange, 7.0+ red
- Sorted newest-first (API-native ordering); tap title bar to force a refresh
- Auto-refreshes every 15 minutes

**MAP screen:**
- CONUS situational map — four independently toggleable layers, placed at their real coordinates: active wildfires, US M3.5+ earthquakes from the last 30 days, significant county power outages, and active severe-weather warnings
- State outlines are embedded Natural Earth boundaries in PROGMEM — no tile server, no basemap download
- Fire markers in bright orange; earthquake rings in neon green, sized by magnitude; outages as amber bolts (a ring marks counties over 10,000 customers); storm warnings as red hazard triangles, sized and filled by severity — filled for a tornado warning, outlined with a core pixel for a severe thunderstorm, the smaller outline for a flash flood
- One horizontal layer bar under the map, four evenly spaced touch cells in FIRE / QUAKE / GRID / STORM order, each with its icon and count: tap a cell to show/hide that layer. All four are on by default and the choice survives reboots
- A white crosshair marks the device's location
- Near-overlapping markers are decluttered so the map stays readable at 320 × 240 (fires and outages are nudged aside rather than dropped); storm warnings are laid down first, so they win the space
- Tap the title bar to force every layer to refresh
- The quake layer uses a dedicated CONUS query; the USGS screen keeps its global M3.5+ feed untouched
- GRID shows only counties at or above the Worker's threshold (default 1,000 customers out, `?min=` overrides it) — a quiet day is meant to look quiet, not to be padded with five-customer dots
- STORM covers tornado, severe thunderstorm and flash flood **warnings** only; watches and advisories stay off the map. Re-issued and overlapping copies are collapsed in the Worker
- GRID and STORM are summarized server-side by Quantum-Meteor (`/gridmap`, `/storms`): county FIPS is resolved to a centroid from a bundled Census table, and NWS zone-issued alerts — which carry no polygon — are placed by their SAME county code

**WX MAP screen — the weather map:**
- The second CONUS map: instead of hazards, it shows the weather itself — 24-hour rain, current temperature, wind, and smoke / US AQI — on the same basemap and four-cell bar as MAP
- Data comes from the Quantum-Meteor Worker (`/wxmap`), which samples a 12 × 7 grid snapped to county centroids so every sample is on land — no ocean cells — and returns one compact ~1.5 KB payload; keyless, 15-minute device cache
- TEMP prints the °F value at each point, coloured blue (freezing) → cyan → green → yellow → orange → red (95°F+)
- RAIN prints inches only where at least 0.05" fell, in blue tones
- WIND is a bold downwind arrow only at 10 mph+ — yellow 10–24, orange 25–39, red 40+ — so calm areas stay clean
- SMOKE prints the US AQI only above 50: the active theme color at 51–100, then orange, red, purple and maroon as it worsens
- All four layers can be toggled independently from the bar and can be on at once. The bar also shows the value at the sampled point nearest home, so it doubles as a local conditions strip (rain inches, °F, mph, AQI)
- TEMP and RAIN share the upper text line; WIND and SMOKE share the lower one. State lines are drawn under the labels, and the white crosshair marks home
- Tap the title bar to force a refresh

**OUTAGES screen:**
- US power outages — national reported total, active incidents, and the top four states by customers out
- Two 24-hour sparklines: national and the caller's own state (30 bars, max-per-bucket so spikes survive; the current bar is white)
- Each chart shows current, 24 h peak, and direction (amber ▲ rising, green ▼ falling, theme-colored flat)
- The incident count and the "24H" chart tags are white
- Source: [MassOutage](https://massoutage.com) — county-level reports from ~900 utility feeds with a true 24 h history, credited on the page. No feed covers every utility, so the headline is labeled **REPORTED OUT** rather than a national total
- Data via Quantum-Meteor API (`/grid`), 10-minute cache. If the source goes down, the last good data is shown for up to 6 hours
- Nothing to set up on the device. Running your own Worker? It needs a free MassOutage API key (`npx wrangler secret put MO_API_KEY`); without one it uses the DOE/ORNL ODIN feed, which stopped updating on 2026-12-08
- Tap title bar to force refresh; no scrolling

**VOLCANOES screen:**
- USGS volcano activity — Yellowstone volcano tracking plus currently elevated volcanoes
- Color-coded status dot: GREEN (normal), YELLOW (advisory), ORANGE (watch), RED (warning)
- Two-line per volcano: name on top, observatory / alert level / last-update timestamp below
- Sorted newest-first; tap title bar to force a refresh
- Auto-refreshes on the hour

**NEWS screen:**
- Breaking news from r/news — crime, disasters, major incidents. Strictly moderated (no fluff, no opinion).
- Two-line headline format with word-boundary wrapping for readability
- Sorted newest-first by date
- Vertical swipe scrolling — up to 24 headlines, swipe up/down to page through all entries
- Tap title bar to force a data re-fetch; scroll position resets to top on refresh
- No API key required

**ALMANAC screen:**
- Solar day timeline calculated from GPS coordinates — no API needed
- 9 phases: astronomical dawn, nautical dawn, civil dawn, sunrise, solar noon, sunset, civil dusk, nautical dusk, astronomical dusk
- Each phase shows calculated time, phase label, and practical field note (e.g. "Horizon visible", "Golden hour begins")
- Daylight duration hero line at top (e.g. "10h 23m of daylight")
- Falls back to OpenWeatherMap sunrise/sunset times when available

**Somnus Intelligent Power Management:**
- **Tap to wake** — the screen wakes on a single tap whenever it is dark from the inactivity Sleep Timer or from the Scheduled Sleep window
- Inactivity sleep (Sleep Timer) blanks the panel and backlight and keeps the ESP32 connected, so the wake is instant
- Scheduled sleep (SCHED) deep-sleeps the ESP32 through the window, with a timer wake at WAKE and a touch wake on GPIO 36 (EXT0). A tap wakes the device early; it then gets a one-minute grace before the schedule can put it back to sleep
- **Power-off wake (PWR OFF)** — the settings power button deep-sleeps the ESP32 with the panel and backlight held off, and a **single tap on the screen** wakes it again. A PWR OFF wake skips the ten-endpoint boot prefetch, so it lands on the last screen in a couple of seconds instead of a splash parade, and from there it behaves like any normal boot — it stays on until you tap PWR OFF again. Holding the screen for 2 seconds anywhere sends it straight back to sleep if you change your mind

**SETTINGS screen:**
- **Sleep Timer** — panel and backlight auto-off after inactivity (OFF / 15s / 30s / 1m / 5m). While dark the device stops redrawing, auto-rotation and scheduled fetches; tap or swipe to wake and the screen redraws immediately
- **Scheduled Sleep & Wake Timer** — daily schedule to deep-sleep through configured sleep hours (e.g. 10PM–7AM), every day. Toggle on with SCHED, then tap SLEEP and WAKE to cycle through preset hours. At the sleep hour the ESP32 holds the backlight off and enters ultra-low-power deep sleep, waking on a timer at the configured WAKE hour or early on a touch. A scheduled wake skips the ten-endpoint boot prefetch, fetches weather immediately, and gives you a minute of grace before the schedule re-enforces. Independent of the inactivity timer — when no schedule is set, the quick timer blanks the backlight while the ESP32 stays connected
- 6-step brightness — AUTO (LDR light sensor), DIM, LOW, MED, HIGH, MAX; saved across reboots
- Screen auto-rotate interval (off / 5s / 10s / 30s / 1m)
- 14 per-page rotation checkboxes (2 rows × 7, all 14 cells used) — toggle which screens are included in auto-rotate
- **Favorite screens** — double-tap any page checkbox to mark it as a favorite (amber highlight). Favorites are interspersed between regular screens during rotation (e.g. Fav, 2, Fav, 3, Fav, 4…), so your most-used screens appear twice as often. Multiple favorites cycle round-robin. Double-tap again to un-favorite; disabling a page auto-clears its favorite
- **E - I N K** — inverts the display to white-background / black-foreground (double outline when on), toggled from the settings screen
- **Location (Z I P)** — tap Z I P to enter a 5-digit US ZIP on the number keypad (DEL / OK / CANCEL). OK geocodes with Open-Meteo and saves it to NVS, then reboots so weather, AQI, NWS alerts and the almanac sun times all follow the new point; AUTO returns to the automatic IP location. The top bar shows the new place name

- 9 theme accent colors, saved across reboots
- **Auto Reboot Toggle** — tap A U T O to enable/disable the 5-hour periodic ESP.restart() that prevents heap fragmentation. Theme-color border when ON, dim when OFF. Defaults to ON — toggle OFF for long-running uptime testing.
- Power Off — one tap on P O W E R puts the device into deep sleep: the panel is blanked and put into driver sleep-in, the backlight pin is held off, and the CPU stops. The touch controller stays powered on its IRQ line, so a **single tap on the panel** brings it back — no need to reach the board's reset or power switch. A PWR OFF wake stays on until you tap PWR OFF again; holding the panel for 2 seconds sends it straight back to sleep

**General:**
- Auto-detects location via IP geolocation; no config needed beyond WiFi credentials. Override it with a ZIP from SETTINGS (SETTINGS → Z I P → code → AUTO to return to IP)
- Weather data via Open-Meteo; no API key required
- Refreshes at the top of each hour
- Tap the title bar on any screen to force an immediate data re-fetch (weather screens) or data-screen refresh (SOLAR, FIRES, USGS, OUTAGES, NEWS, MAP, WX MAP)
- **Double-tap to pause rotation** — while auto-rotate is enabled, double-tap the content area (between the top and bottom bars) on any rotation page, NOW through WX MAP, to pause the rotation; double-tap again to resume. SETTINGS is excluded because its page checkboxes have their own double-tap, and on MAP and WX MAP the top bar and layer bar keep their own taps. The toggle waits out the triple-tap window, so a third quick tap still reboots rather than toggling rotation
- **Triple-tap reboot** — three taps in quick succession (each within 600 ms of the last) anywhere between the top and bottom bars restarts the firmware and shows "Rebooting...". Works on the data screens, NOW through NEWS; ALMANAC, MAP, WX MAP and SETTINGS use body taps for their own controls, so they are excluded. A screen change, a swipe or a tap in either bar breaks the sequence
- FIRES and USGS text uses the active theme color; FIRES state tags and acreage are white, and USGS magnitudes run green -> yellow-green -> yellow -> orange -> red (3.5 / 4.0 / 5.0 / 6.0 / 7.0+). Legend values on MAP / WX MAP are white
- 15 screens total: NOW, HOURLY, 5-DAY, SOLAR, ALERTS, AEWS, FIRES, USGS, OUTAGES, VOLCANOES, NEWS, ALMANAC, MAP, WX MAP, SETTINGS

### Setup

| Board | Firmware File | How to Identify |
|-------|--------------|-----------------|
| **ESP32-32E** (1-USB) | `CYD-Weather-1usb.bin` | Single USB port, "ESP32-32E" on chip |
| **2-USB** (2 USB ports) | `CYD-Weather-2usb.bin` | Two USB ports, any chip marking |

These are **merged flash images** — bootloader + partition table + application firmware combined into a single file. Flash at offset **0x00** with any ESP32 tool (esptool, ESP32 Flash Download Tool, BinForge, etc.). No need to hunt down separate bootloader or partition files.

Flash the correct firmware for your board from the latest release, then provision WiFi from the SD card:

1. Create `wifi.txt` on the SD card.
2. Put your WiFi network name on line 1.
3. Put your WiFi password on line 2.
4. Insert the SD card and boot the CYD.
5. After the first successful boot, credentials are saved to NVS and the SD card can be removed.
6. Delete `wifi.txt` from the SD card.

**Updating?** The merged image overwrites the saved settings (WiFi, ZIP, theme, calibration). Put `wifi.txt` back on the SD card before you flash, then go through calibration again.

### Build

Build from source with PlatformIO:

```bash
# ESP32-32E (1-USB)
pio run --environment cyd_weather

# 2-USB
pio run --environment cyd_weather_2usb
```

After a successful build, the post-build script `merge_bin.py` automatically merges bootloader + partition table + application firmware into a single flashable image at the project root:

| Environment | Source Name | Release Name |
|-------------|-------------|-------------|
| `cyd_weather` | `merged-firmware-cyd_weather.bin` | `CYD-Weather-1usb.bin` |
| `cyd_weather_2usb` | `merged-firmware-cyd_weather_2usb.bin` | `CYD-Weather-2usb.bin` |

Flash the merged file at offset **0x00**. No extra dependencies needed — the post-build merge uses esptool.py bundled with PlatformIO.

### Credential Safety

- WiFi credentials are not committed to Git.
- The release firmware does not require an API key.
- Open-Meteo is used for weather data, so no weather service token is baked into the build.


## First-Boot Calibration (2-USB only)

On first boot, the firmware walks through **two** calibration steps to match your board's specific LCD and digitizer orientation. All settings are saved to NVS and never repeat after calibration — use **serial `T` command** or flash a fresh device to re-trigger.

### Step 1: Display Mode (LCD orientation)

The ILI9341 display on 2-USB boards can be mounted in different physical orientations. The firmware cycles through four hardware modes — tap the screen to cycle, hold your finger for 2 seconds to confirm.

**The four modes are:**

| Mode | MADCTL | What it does | Who needs it |
|------|--------|-------------|-------------|
| **0** | `0x28` | Swaps rows & columns — 90° rotation fix | Portrait-glass panels (rare) |
| **1** | `0xA8` | Swap + Y-mirror | Portrait-glass, physically flipped |
| **2** | `0x00` | Clean landscape — no swap, no mirror | Landscape-glass panels (common) |
| **3** | `0x80` | Y-mirror only — like v1.1.7 original | Landscape-glass, physically flipped (most 2-USB) |

A large asymmetric reference pattern (triangle, L-bracket, ring, crosshair, and a center "T") shows on screen so you can see each mode's effect clearly. Pick the one where the text reads correctly and the corner markers are in the right places.

**If the touch doesn't match the display** (e.g. taps register 180° off), that's normal — touch calibration comes next. Finish display calibration first, then touch.

### Step 2: Touch (digitizer orientation)

After display mode is confirmed, a touch calibration screen appears. A cursor follows your finger — tap to cycle through the four XPT2046 digitizer rotations until the cursor tracks your finger without offset. Four crosshair targets in the corners let you verify alignment. Hold 2 seconds to confirm.

## 2-USB Variant Notes

The "2-USB" label covers several hardware revisions. Known differences:

- **Display glass orientation**: Some 2-USB boards mount the ILI9341 in landscape (modes 2–3), others in portrait (modes 0–1). The first-boot calibration handles all four.
- **Touch controller**: All known 2-USB variants use XPT2046 (same as 1-USB), but digitizer rotation varies — the first-boot touch calibration handles this.
- **TFT_RST pin**: Most 2-USB boards work with RST unconnected (the ILI9341 self-resets on power-on). A subset need RST connected to GPIO 4. If you get a **solid black screen with a faint red LED** on power-up, try the 2-USB binary — if that also fails, compile from source with `-DTFT_RST=4` in `platformio.ini` build_flags.
- **SPI frequency**: The default 27 MHz works on all tested boards. If you see display corruption (glitchy pixels, wrong colors), try dropping to 20 MHz by adding `-DSPI_FREQUENCY=20000000` to build_flags.

### Troubleshooting Checklist

**Screen stays black after flashing:**
1. **Verify the right binary** — `CYD-Weather-2usb.bin` for 2-USB boards, `CYD-Weather-1usb.bin` for 1-USB
2. **Offset 0x00** — flash the merged binary at offset 0, not the raw firmware.bin
3. **Try TFT_RST=4** — some 2-USB boards need GPIO4 as display reset. Compile with `-DTFT_RST=4`
4. **First-boot calibration** — if the screen lights up but looks wrong, the on-screen calibration should find the right mode. If it doesn't appear, connect via serial and type `M` to cycle modes, `T` to cycle touch rotation

**Display is rotated 90°:**
- Cycle through modes 0–3 via serial `M`. One of them will be correct.
- If none work, your board may need a different TFT_RST or SPI frequency — see notes above.

**Touch is offset or 180° off:**
- Type `T` over serial to cycle through touch rotations.
- Or re-run full calibration from **serial `T` command**.


Built by xXQuantum-SmokeXx, with development assistance from Codex & Claude Code.

UI design ported from the "QuantumSix" "VR project", originally developed in collaboration with "Six" & "Nova"...
