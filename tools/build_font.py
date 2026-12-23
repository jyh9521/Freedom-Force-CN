"""Draw the glyph sheets of the game and the table the plug-in reads them with.

usage: build_font.py [--fonts DIR] [--out DIR] [--preview FILE]

Three sheets are written to OUT/Data/Art/library/interface_elements, and font_table.h to OUT.
The large and the small sheet share one layout; the small one has half the size. The third sheet is
white and holds only the characters of the status window.
"""
import argparse
import json
import struct
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont

import fonts
import text

ROOT = Path(__file__).resolve().parent.parent
LOCALE = ROOT / "locales" / "zh-CN"
FOLDER = "Data/Art/library/interface_elements"

ROW = 26  # height of a text line of the original sheet, in 480ths of the screen
CELL = 58  # the same height on the large sheet
EM = 49  # size of a Chinese character on the large sheet
BASELINE = 44  # from the top of the cell
GAP = 3
TOP = 2  # rows kept for the markers that the game's own reader looks for
SIZE = (4096, 2048)
MARKERS = 224
STATUS_SIZE = (1024, 512)
STATUS_KEYS = ("STATUS_", "TEXTBOX_LOADSTATUS")
ASCII = [chr(c) for c in range(0x21, 0x7F)]


def targets():
    for name in ("strings", "captions"):
        for e in json.loads((LOCALE / (name + ".json")).read_text(encoding="utf-8"))["strings"]:
            if e["disposition"] == "translated":
                yield e["id"], e["target"]


def layout(chars, font, size):
    """Return [(char, code, x, y, advance)] on the large scale."""
    x, y, result = 0, TOP, []
    for ch in chars:
        data = text.encode(ch)
        code = data[0] if len(data) == 1 else data[0] << 8 | data[1]
        width = EM if len(data) == 2 else max(2, round(font.getlength(ch) / 2 + 0.49) * 2)
        width += width & 1
        step = width + GAP + (width + GAP) % 2
        if x + step > size[0]:
            x, y = 0, y + CELL
        if y + CELL > size[1]:
            raise SystemExit("build_font: the sheet is full")
        result.append((ch, code, x, y, width))
        x += step
    return result


def draw(places, path, size, divide):
    font = ImageFont.truetype(str(path), EM / divide)
    sheet = Image.new("L", (size[0] // divide, size[1] // divide))
    pen = ImageDraw.Draw(sheet)
    for ch, _, x, y, width in places:
        left = x + (width - font.getlength(ch) * divide) / 2
        pen.text((left / divide, (y + BASELINE) / divide), ch, font=font, fill=255, anchor="ls")
    return np.asarray(sheet)


def tga(alpha, shade):
    h, w = alpha.shape
    pixels = np.zeros((h, w, 4), np.uint8)
    pixels[..., :3] = shade
    pixels[..., 3] = alpha
    pixels[0] = 0
    pixels[0, :MARKERS] = (0, 0, 255, 0)  # stored as blue, green, red, alpha
    return struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 8) + pixels[::-1].tobytes()


def table(name, places):
    lines = ["static const GlyphPlace %s[] = {" % name]
    for _, code, x, y, width in sorted(places, key=lambda p: p[1]):
        lines.append("    {0x%04X, %d, %d, %d}," % (code, x, y, width))
    return lines + ["};", ""]


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--fonts", type=Path, default=fonts.FONT_DIR)
    p.add_argument("--out", type=Path, default=ROOT / "build" / "package")
    p.add_argument("--table", type=Path, default=ROOT / "build" / "font_table.h")
    p.add_argument("--preview", type=Path)
    a = p.parse_args()
    path = a.fonts / fonts.TEXT_FONT
    font = ImageFont.truetype(str(path), EM)
    from fontTools.ttLib import TTFont
    known = TTFont(str(path)).getBestCmap()

    every = list(targets())
    chars = ASCII + sorted({c for _, t in every for c in t if ord(c) > 0x7F})
    status = ASCII + sorted({c for k, t in every if k.startswith(STATUS_KEYS) for c in t if ord(c) > 0x7F})
    lost = [c for c in chars if ord(c) not in known]
    if lost:
        raise SystemExit("build_font: the font has no %s" % "".join(lost))

    folder = a.out / FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    main_places, status_places = layout(chars, font, SIZE), layout(status, font, STATUS_SIZE)
    large = draw(main_places, path, SIZE, 1)
    (folder / "font_zh_large.tga").write_bytes(tga(large, 0))
    (folder / "font_zh_small.tga").write_bytes(tga(draw(main_places, path, SIZE, 2), 0))
    (folder / "font_zh_status.tga").write_bytes(tga(draw(status_places, path, STATUS_SIZE, 1), 255))
    head = ["// Written by tools/build_font.py.", "#pragma once", "",
            "struct GlyphPlace { unsigned short code, x, y, width; };", "",
            "constexpr float SHEET_W = %d.0f, SHEET_H = %d.0f;" % SIZE,
            "constexpr float STATUS_W = %d.0f, STATUS_H = %d.0f;" % STATUS_SIZE,
            "constexpr float CELL_H = %d.0f, LINE_H = %d.0f, SPACE_W = %d.0f;" % (CELL, ROW, EM // 3 + 1), ""]
    a.table.parent.mkdir(parents=True, exist_ok=True)
    a.table.write_text("\n".join(head + table("SHEET", main_places) + table("STATUS_SHEET", status_places)), encoding="ascii")
    if a.preview:
        Image.fromarray(255 - large).save(a.preview)
    print("%d characters, %d on the status sheet" % (len(chars), len(status)))


if __name__ == "__main__":
    main()
