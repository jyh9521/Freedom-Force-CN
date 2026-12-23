"""Draw the glyph sheets of the game and the table the plug-in reads them with.

usage: build_font.py [--fonts DIR] [--out DIR] [--preview FILE]

Three sheets are written to OUT/Data/Art/library/interface_elements, and font_table.h to OUT.
The large and the small sheet share one layout; the small one has half the size. They take the place of
the comic font. The third sheet is white, has the size of the small one, and replaces the system font.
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
LATIN = 46  # size of the comic letters beside the Chinese characters
SMALL_CAPS = 0.9  # the comic font has small capitals in place of the lower-case letters
PIXEL_EM = 48  # four units for each pixel of the pixel font
ASCII = [chr(c) for c in range(0x21, 0x7F)]


def targets():
    for name in ("strings", "captions"):
        for e in json.loads((LOCALE / (name + ".json")).read_text(encoding="utf-8"))["strings"]:
            if e["disposition"] == "translated":
                yield e["id"], e["target"]


class Comic:
    """Chinese characters and letters come from two fonts."""

    em = EM

    def __init__(self, folder, divide=1):
        self.divide = divide
        self.chinese = ImageFont.truetype(str(folder / fonts.COMIC), EM / divide)
        self.letters = ImageFont.truetype(str(folder / fonts.COMIC_LATIN), LATIN / divide)
        self.small = ImageFont.truetype(str(folder / fonts.COMIC_LATIN), LATIN * SMALL_CAPS / divide)

    def pick(self, ch):
        """Return the font and the character that stand for `ch`."""
        if ord(ch) > 0x7F:
            return self.chinese, ch
        return (self.small, ch.upper()) if ch.islower() else (self.letters, ch)

    def length(self, ch):
        font, shown = self.pick(ch)
        return font.getlength(shown) * self.divide


class Pixel:
    em = PIXEL_EM

    def __init__(self, folder, divide=1):
        self.divide = divide
        self.font = ImageFont.truetype(str(folder / fonts.SYSTEM), PIXEL_EM / divide)

    def pick(self, ch):
        return self.font, ch

    def length(self, ch):
        return self.font.getlength(ch) * self.divide


def layout(chars, face, size):
    """Return [(char, code, x, y, advance)] on the large scale."""
    x, y, result = 0, TOP, []
    for ch in chars:
        data = text.encode(ch)
        code = data[0] if len(data) == 1 else data[0] << 8 | data[1]
        width = face.em if len(data) == 2 else max(2, round(face.length(ch) / 2 + 0.49) * 2)
        width += width & 1
        step = width + GAP + (width + GAP) % 2
        if x + step > size[0]:
            x, y = 0, y + CELL
        if y + CELL > size[1]:
            raise SystemExit("build_font: the sheet is full")
        result.append((ch, code, x, y, width))
        x += step
    return result


def draw(places, face, size):
    divide = face.divide
    sheet = Image.new("L", (size[0] // divide, size[1] // divide))
    pen = ImageDraw.Draw(sheet)
    for ch, _, x, y, width in places:
        font, shown = face.pick(ch)
        left = x + (width - face.length(ch)) / 2
        pen.text((left / divide, (y + BASELINE) / divide), shown, font=font, fill=255, anchor="ls")
    return np.asarray(sheet)


def single(ch, face, whole):
    """Draw one character alone, as large as its place on the sheet. `whole` is the face of the large scale."""
    places = layout([ch], whole, SIZE)
    _, _, x, y, width = places[0]
    d = face.divide
    return draw(places, face, (width + 2 * d, y + CELL))[y // d:, x // d:(x + width) // d]


def read_tga(path):
    """The opacity of a sheet, the top row first."""
    data = path.read_bytes()
    w, h = struct.unpack_from("<HH", data, 12)
    return np.frombuffer(data, np.uint8, w * h * 4, 18).reshape(h, w, 4)[::-1, :, 3]


def characters():
    return ASCII + sorted({c for _, t in targets() for c in t if ord(c) > 0x7F})


def problems(plugin, package, folder=fonts.FONT_DIR):
    """Compare a compiled plug-in and the sheets of a package with the translation as it is now."""
    code, result = plugin.read_bytes(), []
    comic, pixel = (layout(characters(), face(folder), SIZE) for face in (Comic, Pixel))
    for name, places in (("comic", comic), ("system", pixel)):
        rows = b"".join(struct.pack("<4H", *p[1:]) for p in sorted(places, key=lambda p: p[1]))
        if rows not in code:
            result.append("%s does not have the places of the %s font" % (plugin.name, name))
    for name, places, face in (("large", comic, Comic(folder)), ("small", comic, Comic(folder, 2)), ("status", pixel, Pixel(folder, 2))):
        drawn = draw(places, face, SIZE).copy()
        drawn[0] = 0
        if not np.array_equal(drawn, read_tga(package / FOLDER / ("font_zh_%s.tga" % name))):
            result.append("font_zh_%s.tga is out of date" % name)
    return result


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
    from fontTools.ttLib import TTFont
    chars = characters()
    chinese = chars[len(ASCII):]
    for name, wanted in ((fonts.COMIC, chinese), (fonts.COMIC_LATIN, ASCII), (fonts.SYSTEM, ASCII + chinese)):
        known = TTFont(str(a.fonts / name)).getBestCmap()
        lost = [c for c in wanted if ord(c) not in known]
        if lost:
            raise SystemExit("build_font: %s has no %s" % (name, "".join(lost)))

    folder = a.out / FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    main_places = layout(chars, Comic(a.fonts), SIZE)
    status_places = layout(chars, Pixel(a.fonts), SIZE)
    large = draw(main_places, Comic(a.fonts), SIZE)
    status = draw(status_places, Pixel(a.fonts, 2), SIZE)
    (folder / "font_zh_large.tga").write_bytes(tga(large, 0))
    (folder / "font_zh_small.tga").write_bytes(tga(draw(main_places, Comic(a.fonts, 2), SIZE), 0))
    (folder / "font_zh_status.tga").write_bytes(tga(status, 255))
    head = ["// Written by tools/build_font.py.", "#pragma once", "",
            "struct GlyphPlace { unsigned short code, x, y, width; };", "",
            "constexpr float SHEET_W = %d.0f, SHEET_H = %d.0f;" % SIZE,
            "constexpr float STATUS_W = %d.0f, STATUS_H = %d.0f;" % SIZE,
            "constexpr float CELL_H = %d.0f, LINE_H = %d.0f, SPACE_W = %d.0f;" % (CELL, ROW, EM // 3 + 1), ""]
    a.table.parent.mkdir(parents=True, exist_ok=True)
    a.table.write_text("\n".join(head + table("SHEET", main_places) + table("STATUS_SHEET", status_places)), encoding="ascii")
    if a.preview:
        view = Image.new("L", (1400, 900), 255)
        view.paste(Image.fromarray(255 - large[:600, :1400]), (0, 0))
        view.paste(Image.fromarray(255 - status[:300, :1400]), (0, 600))
        view.save(a.preview)
    print("%d characters" % len(chars))


if __name__ == "__main__":
    main()
