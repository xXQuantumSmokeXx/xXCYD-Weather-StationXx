"""Redraw the precipitation icons in src/ui/meteo_icons.cpp.

The Meteocons masters are animated, and the rasteriser froze them on frame 0:
rain and drizzle came out as a cloud with one stub, snow as a bare cloud, all
nearly identical to overcast. This rebuilds the five icons from the clean cloud
icons already in the file (cloudy / partly_cloudy_*): the cloud moves up to make
room and gets a proper field of drops or flakes underneath.

The sources are never modified, so the script can be re-run at any time. Run it
again after gen_meteoicons.py, which overwrites the file.

    python scripts/gen_precip_icons.py
"""
import math
import os
import re

CPP = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                   "..", "src", "ui", "meteo_icons.cpp")
SIZES = (48, 40, 32)
SS = 8                      # supersampling per axis
RAIN_565, SNOW_565 = 0x0AFA, 0x867F

# Shapes in 48 px units. Streaks are (x, y, length) from the top end, leaning
# left; flakes are (x, y) centres. Flake rows are staggered.
RAIN = [(12, 34, 6), (21, 34, 6), (30, 34, 6), (39, 34, 6)]
DRIZZLE = [(14, 35, 2.5), (25, 35, 2.5), (36, 35, 2.5)]
SNOW = [(12, 36), (24, 36), (36, 36), (18, 43), (30, 43)]
LEAN = 0.36                 # dx per dy

# target: (source cloud, shapes, stroke radius)
ICONS = {
    "drizzle": ("cloudy", DRIZZLE, 1.15),
    "rain": ("cloudy", RAIN, 1.3),
    "snow": ("cloudy", SNOW, None),
    "partly_cloudy_day_rain": ("partly_cloudy_day", RAIN, 1.3),
    "partly_cloudy_night_rain": ("partly_cloudy_night", RAIN, 1.3),
}


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)
    t = max(0.0, min(1.0, t))
    return math.hypot(px - ax - t * dx, py - ay - t * dy)


def strokes(shapes, radius):
    if radius is not None:
        return [(x, y, x - ln * LEAN, y + ln, radius) for x, y, ln in shapes]
    out = []                # snow: six-armed flakes
    for x, y in shapes:
        for k in range(3):
            a = math.pi * (0.5 + k / 3)
            out.append((x - 2.7 * math.cos(a), y - 2.7 * math.sin(a),
                        x + 2.7 * math.cos(a), y + 2.7 * math.sin(a), 0.65))
    return out


def coverage(size, segs):
    k = 48 / size
    # Thin strokes must not vanish at 32 px: keep them about a pixel wide.
    segs = [(a, b, c, d, max(r, 0.5 * k)) for a, b, c, d, r in segs]
    out = [0] * (size * size)
    for y in range(int(30 / k), size):
        for x in range(size):
            near = [s for s in segs
                    if abs((x + .5) * k - (s[0] + s[2]) / 2) < 6
                    and abs((y + .5) * k - (s[1] + s[3]) / 2) < 7]
            if not near:
                continue
            hit = 0
            for i in range(SS * SS):
                px = (x + (i % SS + .5) / SS) * k
                py = (y + (i // SS + .5) / SS) * k
                hit += any(seg_dist(px, py, *s[:4]) <= s[4] for s in near)
            out[y * size + x] = hit * 255 // (SS * SS)
    return out


def main():
    text = open(CPP, encoding="utf-8", newline="").read()
    eol = "\r\n" if "\r\n" in text else "\n"

    def pattern(name):
        return re.compile(r"(\b%s\[\d+\] = \{)(.*?)(\};)" % name, re.S)

    def read(name):
        return [int(v) for v in re.findall(r"\d+", pattern(name).search(text)[2])]

    def write(name, data, per_line):
        nonlocal text
        body = eol + "".join(
            "  " + ",".join(map(str, data[i:i + per_line])) + "," + eol
            for i in range(0, len(data), per_line))
        text, n = pattern(name).subn(lambda m: m[1] + body + m[3], text)
        assert n == 1, name

    for key, (src, shapes, radius) in ICONS.items():
        colour = SNOW_565 if key == "snow" else RAIN_565
        for size in SIZES:
            a = read(f"m_{src}_{size}_a")
            px = read(f"m_{src}_{size}_px")
            top = next(y for y in range(size) if max(a[y * size:(y + 1) * size]) > 40)
            shift = top * size                          # cloud up to row 0
            a = a[shift:] + [0] * shift
            px = px[shift:] + [0] * shift
            for i, c in enumerate(coverage(size, strokes(shapes, radius))):
                if c > a[i]:
                    a[i], px[i] = c, colour
            write(f"m_{key}_{size}_a", a, 24)
            write(f"m_{key}_{size}_px", px, 12)

    with open(CPP, "w", encoding="utf-8", newline="") as f:
        f.write(text)


if __name__ == "__main__":
    main()
