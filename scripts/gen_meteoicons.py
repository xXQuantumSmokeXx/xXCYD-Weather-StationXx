"""Turn the Meteocons (MIT) masters into C arrays for the CYD.

Reads the 512 px RGBA masters produced by resvg, crops to the content box,
downscales (premultiplied so the edges do not darken) to the three icon sizes
the UI uses (48 / 40 / 32), and emits src/ui/meteo_icons.{h,cpp}.

Format per icon/size: RGB565 plane + 8-bit alpha plane, both in flash.
"""
import os
import sys
from PIL import Image

SRC = os.path.dirname(os.path.abspath(__file__))
HI = os.path.join(SRC, "svg")
OUT_DIR = r"D:\CYDLab\CYD-Weather\src\ui"

ICONS = [
    ("clear_day",             "clear-day"),
    ("clear_night",           "clear-night"),
    ("partly_cloudy_day",     "partly-cloudy-day"),
    ("partly_cloudy_night",   "partly-cloudy-night"),
    ("cloudy",                "cloudy"),
    ("fog",                   "fog"),
    ("drizzle",               "drizzle"),
    ("rain",                  "rain"),
    ("snow",                  "snow"),
    ("thunderstorms",         "thunderstorms"),
    ("partly_cloudy_day_rain",   "partly-cloudy-day-rain"),
    ("partly_cloudy_night_rain", "partly-cloudy-night-rain"),
]

SIZES = [48, 40, 32]

# Some masters are square and would fill the whole box, which makes them read
# larger than the cloud icons (whose box width is the cloud's width). Scale
# those down so the moon disc matches the designer's proportion to the clouds
# (256 / 320 = 0.8 in the 128 px viewBox).
SCALE = {"clear-night": 0.8}


def rgb565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def load_cropped(name):
    im = Image.open(os.path.join(HI, f"hi-{name}.png")).convert("RGBA")
    alpha = im.getchannel("A")
    bbox = alpha.getbbox()
    if bbox is None:
        raise SystemExit(f"empty master: {name}")
    x0, y0, x1, y1 = bbox
    side = max(x1 - x0, y1 - y0)
    # 4 % breathing room inside the square so antialiased pixels are not cut.
    side = int(round(side * 1.08 / SCALE.get(name, 1.0)))
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    left = int(round(cx - side / 2))
    top = int(round(cy - side / 2))
    sq = Image.new("RGBA", (side, side), (0, 0, 0, 0))
    sq.paste(im.crop((left, top, left + side, top + side)), (0, 0))
    return sq, (x1 - x0, y1 - y0)


def downscale(sq, size):
    # premultiply so transparent pixels don't bleed dark colour into the edge
    r, g, b, a = sq.split()
    pm = Image.merge("RGBA", (
        r.point(lambda v: v), g.point(lambda v: v), b.point(lambda v: v), a))
    # PIL's resize on RGBA already premultiplies internally in recent versions;
    # doing a straight LANCZOS resize is fine and keeps edges clean on black.
    return pm.resize((size, size), Image.LANCZOS)


def emit(icon_name, size, im):
    px = im.load()
    px_data = []
    a_data = []
    for y in range(size):
        for x in range(size):
            r, g, b, a = px[x, y]
            px_data.append(rgb565(r, g, b))
            a_data.append(a)
    return px_data, a_data


def arr_u16(name, data):
    lines = [f"const uint16_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 12):
        lines.append("  " + ",".join(str(v) for v in data[i:i + 12]) + ",")
    lines.append("};")
    return "\n".join(lines)


def arr_u8(name, data):
    lines = [f"const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 24):
        lines.append("  " + ",".join(str(v) for v in data[i:i + 24]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main():
    hdr = ["// Generated from Meteocons (c) Bas Milius, MIT licence.",
           "// Do not edit by hand - regenerate from the masters with",
           "// the generator script kept out of the tree.",
           "#pragma once",
           "#include <stdint.h>",
           "",
           "enum MeteoIcon {",
           ]
    for i, (key, _) in enumerate(ICONS):
        hdr.append(f"  M_{key.upper()} = {i},")
    hdr.append(f"  M_COUNT = {len(ICONS)}")
    hdr.append("};")
    hdr.append("")
    hdr.append("enum MeteoSize { M_SIZE_48 = 0, M_SIZE_40 = 1, M_SIZE_32 = 2 };")
    hdr.append("")
    hdr.append("struct MeteoImg { const uint16_t *px; const uint8_t *a; uint16_t w; };")
    hdr.append("extern const MeteoImg g_meteoIcons[M_COUNT][3];")
    hdr.append("")

    cpp = ["// Generated from Meteocons (c) Bas Milius, MIT licence.",
           '#include "meteo_icons.h"',
           "#include <TFT_eSPI.h>",
           ""]

    for key, slug in ICONS:
        sq, bbox = load_cropped(slug)
        print(f"{slug:32s} content {bbox[0]}x{bbox[1]}")
        for size in SIZES:
            im = downscale(sq, size)
            px_data, a_data = emit(key, size, im)
            base = f"m_{key}_{size}"
            cpp.append(arr_u16(base + "_px", px_data))
            cpp.append(arr_u8(base + "_a", a_data))

    cpp.append("const MeteoImg g_meteoIcons[M_COUNT][3] = {")
    for key, _ in ICONS:
        row = []
        for size in SIZES:
            row.append(f"{{ m_{key}_{size}_px, m_{key}_{size}_a, {size} }}")
        cpp.append("  {" + ", ".join(row) + "},")
    cpp.append("};")
    cpp.append("")

    with open(os.path.join(OUT_DIR, "meteo_icons.h"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(hdr) + "\n")
    with open(os.path.join(OUT_DIR, "meteo_icons.cpp"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(cpp) + "\n")
    print("emitted")


if __name__ == "__main__":
    main()
