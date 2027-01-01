"""Draw the comic page behind the installer window.

usage: draw_installer.py VERSION PNG

The places of the controls come from src/installer/resource.h. The page is drawn at twice the size of the
window at 96 dpi; the installer brings it to the size it needs.
"""
import math
import random
import re
import subprocess
import sys
from pathlib import Path

from fontTools.pens.recordingPen import RecordingPen
from fontTools.svgLib.path import parse_path
from PIL import Image, ImageDraw, ImageFont

import fonts

ROOT = Path(__file__).resolve().parent.parent
OUT, UP = 2, 2  # size of the result, and how much larger everything is drawn first
K = OUT * UP
INK, PAPER, YELLOW, RED = (20, 18, 28), (246, 232, 200), (255, 214, 40), (222, 38, 44)
LABELS = "安装更新修复卸载关闭改"


def places():
    text = (ROOT / "src/installer/resource.h").read_text(encoding="utf-8")
    return {m[1]: tuple(int(v) for v in m[2].split(",")) for m in re.finditer(r"#define R_(\w+) ([\d, ]+)", text)}


def lettering(name, size):
    return ImageFont.truetype(str(fonts.FONT_DIR / name), round(size * K))


def points(*values):
    return [(x * K, y * K) for x, y in values]


def outline(d, shape, width):
    shape = points(*shape)
    d.line(shape + shape[:2], fill=INK, width=round(width * K), joint="curve")


def dots(image, box, color, step, size):
    """Halftone dots; size(x, y) from 0 to 1 is the share of the largest dot."""
    d = ImageDraw.Draw(image)
    x0, y0, x1, y1 = box
    row, y = 0, y0
    while y <= y1:
        x = x0 + (step / 2 if row % 2 else 0)
        while x <= x1:
            r = step * 0.62 * max(0, min(1, size(x, y)))
            if r > 0.3:
                d.ellipse([(x - r) * K, (y - r) * K, (x + r) * K, (y + r) * K], fill=color)
            x += step
        y += step / 2
        row += 1


def star(cx, cy, outer, inner, spikes, turn=0.0, squeeze=1.0, vary=0):
    rnd = random.Random(7)
    shape = []
    for i in range(spikes * 2):
        r = (outer if i % 2 == 0 else inner) * (1 + (rnd.uniform(-vary, vary) if vary else 0))
        a = turn + math.pi * i / spikes
        shape.append((cx + r * math.sin(a), cy - r * math.cos(a) * squeeze))
    return shape


def scene(w, h):
    """The large panel: rays, dots and a city below the emblem."""
    image = Image.new("RGB", (w * K, h * K), (30, 84, 178))
    d = ImageDraw.Draw(image)
    cx, cy = w / 2, h * 0.52
    for i in range(0, 36, 2):
        a, b = (math.tau * v / 36 for v in (i, i + 1))
        d.polygon(points((cx, cy), (cx + 900 * math.cos(a), cy + 900 * math.sin(a)), (cx + 900 * math.cos(b), cy + 900 * math.sin(b))), fill=(56, 128, 222))
    dots(image, (0, 0, w, h), (18, 48, 122), 9, lambda x, y: (math.hypot((x - cx) / cx, (y - cy) / cy) - 0.72) * 0.85)
    d.polygon(points(*star(cx, cy, 330, 250, 22, 0, 0.42)), fill=YELLOW)
    dots(image, (cx - 250, cy - 100, cx + 250, cy + 100), (255, 150, 30), 7, lambda x, y: 0.75 - math.hypot((x - cx) / 250, (y - cy) / 100) * 0.8)
    rnd = random.Random(11)
    for color, low, high, lit in (((24, 40, 104), 36, 78, None), (INK, 14, 50, YELLOW)):
        x = -6
        while x < w:
            width, height = rnd.randint(26, 50), rnd.randint(low, high)
            height += round(26 * abs(x + width / 2 - cx) / cx)
            top = h - height
            d.rectangle([x * K, top * K, (x + width) * K, h * K], fill=color)
            if rnd.random() < 0.4:
                d.rectangle([(x + width / 2 - 1.2) * K, (top - 12) * K, (x + width / 2 + 1.2) * K, top * K], fill=color)
            if lit:
                for wy in range(round(top) + 7, h - 6, 10):
                    for wx in range(x + 6, x + width - 7, 9):
                        if rnd.random() < 0.38:
                            d.rectangle([wx * K, wy * K, (wx + 4) * K, (wy + 5) * K], fill=lit)
            x += width
    return image


def page(version, target):
    at = places()
    w, h = at["WINDOW"][2:]
    image = Image.new("RGB", (w * K, h * K), PAPER)
    dots(image, (0, 0, w, h), (238, 208, 150), 10, lambda x, y: (y - 250) / h * 0.9)
    d = ImageDraw.Draw(image)

    # the large panel, with a slanted lower edge
    panel = [(14, 14), (w - 14, 14), (w - 14, 262), (14, 278)]
    mask = Image.new("L", image.size, 0)
    ImageDraw.Draw(mask).polygon(points(*panel), fill=255)
    whole = Image.new("RGB", image.size)
    whole.paste(scene(w - 28, 264), (14 * K, 14 * K))
    image.paste(whole, (0, 0), mask)
    outline(d, panel, 5)
    logo = Image.open(ROOT / "assets/logo.png").convert("RGBA")
    logo = logo.crop(logo.getbbox())
    width = 448 * K
    logo = logo.resize((width, round(logo.height * width / logo.width)), Image.LANCZOS)
    image.paste(logo, (w * K // 2 - width // 2, 24 * K), logo)

    # the title in a caption box over the edge of the panel
    title, letters = "《自由力量》简体中文汉化补丁", lettering("ZCOOLQingKeHuangYou-Regular.ttf", 29)
    long = d.textlength(title, letters) / K
    box = [(28, 240), (28 + long + 20, 236), (28 + long + 16, 278), (24, 282)]
    d.polygon(points(*[(x + 5, y + 5) for x, y in box]), fill=INK)
    d.polygon(points(*box), fill=YELLOW)
    outline(d, box, 3)
    layer = Image.new("RGBA", image.size, (0, 0, 0, 0))
    ImageDraw.Draw(layer).text(((26 + 10 + long / 2) * K, 259 * K), title, font=letters, fill=INK, anchor="mm")
    layer = layer.rotate(0.55, Image.BICUBIC, center=((36 + long / 2) * K, 259 * K))
    image.paste(layer, (0, 0), layer)

    # the version in a burst
    cx, cy = w - 84, 232
    burst = star(cx, cy, 62, 44, 13, 0.1, 0.78, 0.07)
    d.polygon(points(*[(x + 5, y + 5) for x, y in burst]), fill=INK)
    d.polygon(points(*burst), fill=RED)
    outline(d, burst, 3)
    d.text((cx * K, cy * K), "v" + version, font=lettering("ComicRelief-Bold.ttf", 20), fill="white", anchor="mm", stroke_width=round(2.2 * K), stroke_fill=INK)

    # the folder
    x, y, fw, fh = at["FOLDER"]
    d.text((x * K, (y - 18) * K), "游戏目录", font=lettering("ZCOOLQingKeHuangYou-Regular.ttf", 17), fill=INK, anchor="lm")
    field = [(x - 8, y - 4), (x + fw + 8, y - 4), (x + fw + 8, y + fh + 4), (x - 8, y + fh + 4)]
    d.polygon(points(*field), fill="white")
    outline(d, field, 3)

    # the balloon for messages; its tail points to the buttons
    x, y, fw, fh = at["STATUS"]
    rect = [(x - 16) * K, (y - 10) * K, (x + fw + 12) * K, (y + fh + 10) * K]
    tail = [(150, y + fh + 8), (186, y + fh + 8), (206, y + fh + 42)]
    d.rounded_rectangle([v + 5 * K for v in rect], 22 * K, fill=INK)
    d.rounded_rectangle(rect, 22 * K, fill="white", outline=INK, width=3 * K)
    d.polygon(points((tail[0][0] - 1, y + fh + 5), (tail[1][0] - 1, y + fh + 5), *tail[1:], tail[0]), fill="white")
    d.line(points(tail[0], tail[2], tail[1]), fill=INK, width=3 * K, joint="curve")

    # a small burst beside the buttons
    cx, cy = 92, 488
    boom = star(cx, cy, 66, 44, 11, 0.2, 0.62, 0.09)
    d.polygon(points(*[(px + 4, py + 4) for px, py in boom]), fill=INK)
    d.polygon(points(*boom), fill=YELLOW)
    outline(d, boom, 3)
    d.text((cx * K, cy * K), "砰！", font=lettering("ZCOOLQingKeHuangYou-Regular.ttf", 33), fill=RED, anchor="mm", stroke_width=round(2 * K), stroke_fill=INK)

    d.rectangle([0, 0, w * K - 1, h * K - 1], outline=INK, width=4 * K)
    image.resize((w * OUT, h * OUT), Image.LANCZOS).save(target, optimize=True)


def label_font(target):
    """The characters on the buttons, for the font inside of the installer."""
    subprocess.run([sys.executable, "-m", "fontTools.subset", str(fonts.FONT_DIR / "ZCOOLQingKeHuangYou-Regular.ttf"),
                    "--text=" + LABELS, "--output-file=" + str(target), "--name-IDs=*"], check=True)


def icons(target):
    """The outlines of assets/icons as C++ tables, scaled to a square of one unit."""
    out = ["// Font Awesome Free, CC BY 4.0. Written by tools/draw_installer.py.", "struct IconPart { char kind; float v[6]; };"]
    for name, table in (("blog", "kBlogIcon"), ("bilibili", "kBilibiliIcon")):
        svg = (ROOT / "assets/icons" / (name + ".svg")).read_text(encoding="utf-8")
        x, y, w, h = (float(v) for v in re.search(r'viewBox="([^"]+)"', svg)[1].split())
        size = max(w, h)
        pen = RecordingPen()
        parse_path(re.search(r'<path d="([^"]+)"', svg)[1], pen)
        out.append("static const IconPart %s[] = {" % table)
        for kind, places in pen.value:
            if kind not in ("moveTo", "lineTo", "curveTo", "closePath", "endPath"):
                raise SystemExit("draw_installer: %s.svg has a %s" % (name, kind))
            values = [v for px, py in places for v in ((px - x + (size - w) / 2) / size, (py - y + (size - h) / 2) / size)]
            out.append("    {'%s', {%s}}," % ({"moveTo": "M", "lineTo": "L", "curveTo": "C"}.get(kind, "Z"), ", ".join("%.5ff" % v for v in values) or "0"))
        out.append("};")
    target.write_text("\n".join(out) + "\n", encoding="utf-8")


if __name__ == "__main__":
    page(sys.argv[1], sys.argv[2])
