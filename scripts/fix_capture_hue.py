"""Repair theme-cyan shades in gallery captures taken at RGB332.

Two losses happen when the frame is dumped as 3-3-2:

1. Blue lags green in dim shades: a 50 % cyan (0,127,127) decodes as (0,109,85)
   because blue only has four levels.
2. The darkest shades lose blue entirely: 25 % cyan (0,64,64) quantises to
   (0,73,0), which is indistinguishable from green.

(1) is fixed by matching blue to green. (2) can only be fixed by context: a
dark green-ish pixel that has cyan neighbours is an anti-aliased edge of a cyan
feature, so it inherits the hue. Genuinely green UI elements (AQI dots, LOW
badges, "flat" arrows) sit in regions with no cyan neighbours and are left
alone.

Usage: python scripts/fix_capture_hue.py ScreenShots/*.png
"""
import sys
from collections import deque
from PIL import Image


def is_cyan(p):
    r, g, b = p
    return r <= 8 and g > 8 and b > 0


def phase1(im):
    px = im.load()
    w, h = im.size
    changed = 0
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            if r <= 8 and g > 8 and 0 < b < g:
                px[x, y] = (r, g, g)          # dim cyan: blue lagging
                changed += 1
            # A grey keeps a *proportional* amount of blue: (109,109,85) is a
            # grey whose blue lagged, while (255,255,0) is saturated yellow and
            # must not be touched. Require blue to be at least 60 % of the level.
            elif (abs(r - g) <= 20 and b < min(r, g) and max(r, g) > 20
                  and b >= 0.6 * min(r, g)):
                px[x, y] = (r, g, min(r, g))  # neutral grey: blue lagging
                changed += 1
    return changed


def phase2(im, radius=3, passes=2):
    """Give dark (blue==0) pixels the cyan hue when cyan is nearby."""
    px = im.load()
    w, h = im.size
    changed = 0
    for _ in range(passes):
        targets = []
        for y in range(h):
            for x in range(w):
                r, g, b = px[x, y]
                # Only dim edges: a bright green glyph (AQI dot, AEWS level,
                # "LOW" badge) can sit next to a cyan halo, and recolouring it
                # would be wrong. Dim pixels are anti-aliasing fringes.
                if r <= 8 and 8 < g < 120 and b == 0:
                    found = False
                    for dy in range(-radius, radius + 1):
                        yy = y + dy
                        if yy < 0 or yy >= h:
                            continue
                        for dx in range(-radius, radius + 1):
                            xx = x + dx
                            if xx < 0 or xx >= w:
                                continue
                            if is_cyan(px[xx, yy]):
                                found = True
                                break
                        if found:
                            break
                    if found:
                        targets.append((x, y, g))
        for x, y, g in targets:
            px[x, y] = (0, g, g)
            changed += 1
    return changed


def main(paths):
    for p in paths:
        im = Image.open(p).convert("RGB")
        a = phase1(im)
        b = phase2(im)
        im.save(p)
        print(f"{p}: {a} dim-shade px, {b} dark-edge px")


if __name__ == "__main__":
    main(sys.argv[1:])
