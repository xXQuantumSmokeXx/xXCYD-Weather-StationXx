#!/usr/bin/env python3
"""Generate a TFT_eSPI VLW smooth-font header from a TrueType face.

TFT_eSPI's smooth fonts are what give anti-aliased text on this panel. The .vlw
format is undocumented upstream; the loader in Extensions/Smooth_font.cpp is the
reference (see the long comment above TFT_eSPI::loadFont). Layout it expects:

  header   6 x int32 BE: gCount, version, size, mboxY(0), ascent, descent
  glyphs   gCount x 7 x int32 BE: unicode, height, width, xAdvance, dY, dX, pad
  bitmaps  gCount x (width * height) bytes, 8-bit alpha, row-major, no padding
  tail     1 byte name len, name, 1 byte PS-name len, name, 1 byte AA flag

  dY = pixels from the baseline UP to the top of the ink box (positive up)
  dX = pixels from the cursor RIGHT to the left edge of the ink box

Example:
  python scripts/gen_vlw.py --font C:/Windows/Fonts/bahnschrift.ttf --size 64 \
      --weight SemiCondensed --chars "0123456789.-" --name num44 --out src/ui/fonts

Writes <out>/<name>.h and <out>/<name>.cpp. Prints the measured digit metrics so
a size can be chosen to match the layout it replaces (font 7 digits are ~48 px
tall and ~27 px wide).
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw, ImageFont


def byte_array(data, per_line=16):
    lines = []
    for i in range(0, len(data), per_line):
        chunk = data[i:i + per_line]
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in chunk) + ",")
    return "\n".join(lines)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--font", required=True, help="path to a .ttf/.otf")
    ap.add_argument("--size", type=int, required=True, help="em size in pixels")
    ap.add_argument("--chars", default="0123456789.-+",
                    help="characters to include, or 'ascii' for 0x20-0x7E + degree")
    ap.add_argument("--name", required=True, help="C identifier for the font array")
    ap.add_argument("--out", default=".", help="output directory")
    ap.add_argument("--weight", default=None,
                    help="variation name for a variable font, e.g. SemiCondensed")
    ap.add_argument("--tracking", type=int, default=0,
                    help="extra px added to every glyph advance (letter spacing)")
    ap.add_argument("--dry-run", action="store_true", help="print metrics only")
    args = ap.parse_args()

    font = ImageFont.truetype(args.font, args.size)
    if args.weight:
        try:
            font.set_variation_by_name(args.weight)
        except Exception as exc:  # noqa: BLE001 - report and continue
            print(f"warning: could not set variation {args.weight!r}: {exc}")

    charset = args.chars
    if charset.lower().startswith("ascii"):
        # "ascii" on its own, or "ascii°•" to add extra glyphs on top.
        charset = ("".join(chr(c) for c in range(0x20, 0x7F)) + "\u00b0"
                   + charset[5:])

    glyphs = []
    for ch in sorted(set(charset)):
        code = ord(ch)
        # anchor "ls" = left edge of the advance, baseline
        x0, y0, x1, y1 = font.getbbox(ch, anchor="ls")
        w, h = x1 - x0, y1 - y0
        adv = round(font.getlength(ch)) + args.tracking
        if w <= 0 or h <= 0:            # space and friends: no ink
            glyphs.append((code, 0, 0, adv, 0, 0, b""))
            continue
        img = Image.new("L", (w, h), 0)
        ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=255, anchor="ls")
        glyphs.append((code, h, w, adv, -y0, x0, img.tobytes()))

    # Ascent/descent from the *ink* boxes, not the font's line metrics: the
    # renderer puts the ink top at cursor_y when ascent == max dY, which makes
    # setCursor(x, y); print(s) a drop-in replacement for a bitmap font.
    ascent = max((g[4] for g in glyphs), default=0)
    descent = max((g[1] - g[4] for g in glyphs), default=0)

    # Metrics report: what matters is cap height (digit ink height) and advance.
    probe = "8"
    px0, py0, px1, py1 = font.getbbox(probe, anchor="ls")
    print(f"{os.path.basename(args.font)} size={args.size} "
          f"ink_ascent={ascent} ink_descent={descent} "
          f"digit_h={py1 - py0} digit_w={round(font.getlength(probe))} "
          f"two_digit_w={round(font.getlength('88'))}")

    if args.dry_run:
        return 0

    blob = bytearray()

    def i32(v):
        blob.extend(int(v).to_bytes(4, "big", signed=(v < 0)))

    i32(len(glyphs))     # gCount
    i32(11)              # encoder version (any value; loader discards it)
    i32(args.size)       # nominal size (loader overwrites yAdvance)
    i32(0)               # deprecated mboxY
    i32(ascent)
    i32(descent)

    for code, h, w, adv, dy, dx, _ in glyphs:
        i32(code)
        i32(h)
        i32(w)
        i32(adv)
        i32(dy)
        i32(dx)
        i32(0)           # padding

    bitmap_bytes = 0
    for _code, _h, _w, _adv, _dy, _dx, bmp in glyphs:
        blob.extend(bmp)
        bitmap_bytes += len(bmp)

    # Tail is not parsed by the loader but keep the format honest.
    names = [b"vlwgen", b"vlwgen"]
    for n in names:
        blob.append(len(n))
        blob.extend(n)
    blob.append(1)       # anti-aliased

    os.makedirs(args.out, exist_ok=True)
    header = os.path.join(args.out, f"{args.name}.h")
    source = os.path.join(args.out, f"{args.name}.cpp")
    guard = f"{args.name}_H"

    with open(header, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"""#pragma once
#include <cstdint>

// Generated by scripts/gen_vlw.py - do not edit.
// {os.path.basename(args.font)} @ {args.size}px, {len(glyphs)} glyphs,
// {len(blob)} bytes of font data ({bitmap_bytes} of bitmap).
extern const uint8_t {args.name}[];
""")
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"""#include "{args.name}.h"

// Generated by scripts/gen_vlw.py - do not edit.
const uint8_t {args.name}[] = {{
{byte_array(blob)}
}};
""")

    print(f"wrote {header} and {source} ({len(blob)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
