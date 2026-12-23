"""Draw the rectangles that tests/engine_host.exe wrote, to look at a text the way the game lays it out.

usage: render_quads.py QUADS SHEET PICTURE [--size 1920x1080]
"""
import argparse
import struct
from pathlib import Path

import numpy as np
from PIL import Image


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("quads", type=Path)
    p.add_argument("sheet", type=Path)
    p.add_argument("picture", type=Path)
    p.add_argument("--size", default="1920x1080")
    a = p.parse_args()
    w, h = map(int, a.size.split("x"))
    data = a.quads.read_bytes()
    n = struct.unpack_from("<I", data)[0]
    corners = np.frombuffer(data, "<f4", n * 12, 4).reshape(n, 4, 3)
    uv = np.frombuffer(data, "<f4", n * 8, 4 + n * 48).reshape(n, 4, 2)
    sheet = Image.open(a.sheet).getchannel("A")
    screen = Image.new("L", (w, h), 255)
    for c, t in zip(corners, uv):
        left, right = c[:, 0].min() * w, c[:, 0].max() * w
        top, bottom = c[:, 1].min() * h, c[:, 1].max() * h
        box = (t[3, 0] * sheet.width, t[3, 1] * sheet.height, t[1, 0] * sheet.width, t[1, 1] * sheet.height)
        size = (round(right - left), round(bottom - top))
        if min(size) < 1 or box[2] - box[0] < 1:
            continue
        glyph = sheet.resize(size, Image.BILINEAR, box)
        screen.paste(0, (round(left), round(top)), glyph)
    screen.save(a.picture)


if __name__ == "__main__":
    main()
