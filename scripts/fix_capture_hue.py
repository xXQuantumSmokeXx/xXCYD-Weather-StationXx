"""Restore the cyan hue in gallery captures.

The device dumps frames as RGB332 (3-3-2 bits): blue has only four levels, so a
dimmed cyan - anti-aliased text edges, COL_THEME_DIM rules, the half-bright icon
bodies - decodes visibly teal (e.g. 0,109,85 instead of 0,127,127). Full-bright
cyan and greys are unaffected.

This rewrites the matching pixels so blue tracks green wherever the pixel is a
theme-cyan shade: red essentially zero, green dominant, blue lagging.
"""
import sys
from PIL import Image

def fix(path):
    im = Image.open(path).convert("RGB")
    px = im.load()
    w, h = im.size
    changed = 0
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y]
            if r <= 8 and g > 8 and b < g:
                px[x, y] = (r, g, g)
                changed += 1
    im.save(path)
    print(f"{path}: {changed} px corrected")

if __name__ == "__main__":
    for p in sys.argv[1:]:
        fix(p)
