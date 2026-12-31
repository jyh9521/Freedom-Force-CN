"""Draw the Chinese versions of the pictures that contain words.

usage: build_images.py [--game GAME_DIR] [--out DIR] [--preview PNG]

Only the size of each picture and the places of its words are taken from the game. Every pixel of the
result is drawn here, so the files hold no artwork of the game. The logo of the main menu is the finished
drawing assets/logo.png, four times as wide and as high as the one it takes the place of.
"""
import argparse
import io
import sys
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

import catalog
import fonts

UI = "Art/library/interface_scenes/"
CUT = "Art/library/cut_scenes/"
SCALE = 4

# Words from top to bottom. An empty word leaves its place blank.
HEADINGS = {
    "layer2/resistances/textures/resistances.tga": ("抗性", "玩家"),
    "layer2/player/textures/player.tga": ("抗性", "玩家"),
    "layer2/skin/textures/skin.tga": ("皮肤",),
    "layer2/attributes/textures/attributes.tga": ("一种特性", "特性"),
    "layer2/select_an_attribute/textures/an_attributes.tga": ("一种特性", "特性"),
    "layer2/cost/textures/cost.tga": ("花费",),
    "layer2/cp/textures/cp.tga": ("点数",),
    "layer2/characters/textures/characters.tga": ("角色", "材质"),
    "layer2/material/textures/material.tga": ("角色", "材质"),
    "layer2/select_a_power/textures/a_power.tga": ("一种能力", "一个模型"),
    "layer2/select_a_mesh/textures/a_mesh.tga": ("一种能力", "一个模型"),
    "layer2/session_name/textures/name.tga": ("会话", "名称"),
    "layer2/session_name/textures/session.tga": ("会话", "名称"),
    "layer2/name/textures/name.tga": ("会话", "名称"),
    "layer2/select/textures/select.tga": ("选择",),
    "layer2/select_a_power/textures/select.tga": ("选择",),
    "layer2/select_an_attribute/textures/select.tga": ("选择",),
    "layer2/select_a_mesh/textures/select.tga": ("选择",),
    "layer2/stats/textures/stats.tga": ("属性",),
    "layer2/select_your_squad/textures/select_your_squad.tga": ("小队", "选择你的……"),
    "load/textures/loading.tga": ("正在载入", "……"),
    "loading/textures/loading.tga": ("正在载入", "……"),
}
ORIGINS = tuple(who + "/textures/00_origin.tga" for who in ("Eldiablo", "The_Bullet", "Eve", "Minute_Man", "Manowar", "The_Ant", "Mentor")) + ("Law/textures/LAW_0_origin.tga",)
ORIGIN_GAP = 145  # wide enough for the cut between the third and the fourth character
LOGO = [UI + "mg_ff_team_main/textures/ff_logo_0%d.tga" % i for i in (1, 2)]  # left and right half
SPLIT = ("Alchemiss", "Manbot")
# Colors of the headings from top to bottom: place, red, green, blue
RAMP = ((0, 0.15, 0.3, 0.45, 0.6, 0.75, 1), (255, 236, 200, 150, 100, 68, 50), (255, 248, 230, 205, 181, 164, 156), (255,) * 7)
NOTES = {
    "Law/textures/LAW_8_soon.tga": "很快……",
    "Law/textures/LAW_9_later.tga": "稍后……",
    "Mentor/textures/08_later.tga": "稍后……",
}


def rows(mask, count):
    """Boxes of `count` lines of words in a mask, top to bottom."""
    used = np.flatnonzero((mask > 96).any(1))
    parts = [p for p in np.split(used, np.flatnonzero(np.diff(used) > 1) + 1) if len(p) > 2]
    if len(parts) != count:
        raise SystemExit("build_images: found %d lines, expected %d" % (len(parts), count))
    result = []
    for p in parts:
        columns = np.flatnonzero((mask[p[0]:p[-1] + 1] > 96).any(0))
        result.append((int(columns[0]), int(p[0]), int(columns[-1]) + 1, int(p[-1]) + 1))
    return result


def lettering(word, box, size, weight, slant=0.18, inset=0, gap=70, face=fonts.COMIC):
    """Mask, SCALE times as large as the picture, of a word that fills `box` as well as its shape allows.

    `gap` is the widest space between characters, in 400ths of their size.
    `weight` is the added thickness of the strokes, or the weight of a font that has several.
    """
    left, top, right, bottom = (v * SCALE for v in box)
    left, top, right, bottom = left + inset * SCALE, top + inset * SCALE, right - inset * SCALE, bottom - inset * SCALE
    high = bottom - top
    font = ImageFont.truetype(str(fonts.FONT_DIR / face), 400)
    if face == fonts.TITLE:
        font.set_variation_by_axes([weight])
        weight = 0
    glyphs = []
    for c in word:
        im = Image.new("L", (560, 560))
        ImageDraw.Draw(im).text((80, 60), c, 255, font, stroke_width=weight, stroke_fill=255)
        x0, _, x1, _ = im.getbbox()
        im = im.crop((x0, 0, x1, 560))
        # beside characters the dots are closed up, which leaves the characters more room
        glyphs.append(im.resize((im.width * 6 // 10, 560), Image.LANCZOS) if c == "…" and set(word) != {"…"} else im)
    ys = [g.getbbox() for g in glyphs]
    y0, y1 = min(b[1] for b in ys), max(b[3] for b in ys)
    if set(word) == {"…"}:
        y0, y1 = ys[0][1], ys[0][3]
    lean = round((y1 - y0) * slant)
    room = (right - left) / high * (y1 - y0) - lean  # width in font units when the height is filled
    total = sum(g.width for g in glyphs)
    space = 30 if len(glyphs) < 2 else min(gap, max(16, (room - total) / (len(glyphs) - 1)))
    line = Image.new("L", (round(total + space * (len(glyphs) - 1)) + lean, y1 - y0))
    x = 0
    for g in glyphs:
        line.paste(g.crop((0, y0, g.width, y1)), (round(x), 0))
        x += g.width + space
    line = line.transform(line.size, Image.AFFINE, (1, slant, -lean, 0, 1, 0), Image.BICUBIC)
    factor = min((right - left) / line.width, high / line.height)
    wide = min((right - left) / line.width, factor * 1.2)
    line = line.resize((max(1, round(line.width * wide)), max(1, round(line.height * factor))), Image.LANCZOS)
    mask = Image.new("L", (size[0] * SCALE, size[1] * SCALE))
    mask.paste(line, (round((left + right - line.width) / 2), round((top + bottom - line.height) / 2)))
    return mask


def grow(mask, pixels):
    return mask.filter(ImageFilter.MaxFilter(2 * round(pixels * SCALE) + 1)) if pixels else mask


def heading(old, words):
    """White to blue letters with a black edge and a soft shadow, as in the original headings."""
    size = old.size
    result = Image.new("RGBA", size)
    for word, box in zip(words, rows(np.asarray(old.getchannel("A")), len(words))):
        inset = 1 if set(word) == {"…"} else 3
        mask = lettering(word, box, size, 5, slant=0.25, inset=inset, gap=24)
        edge = grow(mask, 3).filter(ImageFilter.GaussianBlur(SCALE / 2))
        shadow = ImageChops.offset(grow(mask, 2), 2 * SCALE, 3 * SCALE).filter(ImageFilter.GaussianBlur(2 * SCALE))
        alpha = ImageChops.lighter(edge, shadow.point(lambda v: v * 6 // 10)).resize(size, Image.BOX)
        inner = np.asarray(mask.resize(size, Image.BOX), float)[..., None] / 255
        y = np.clip((np.arange(size[1]) - box[1] - 4) / max(1, box[3] - box[1] - 12), 0, 1)
        blue = np.stack([np.interp(y, RAMP[0], c) for c in RAMP[1:]], 1)
        colors = (inner * blue[:, None, :]).round().astype("uint8")
        layer = Image.fromarray(np.dstack([colors, np.asarray(alpha)]), "RGBA")
        result = Image.alpha_composite(result, layer)
    return result


def flat(size, mask, color, edge, alpha=True):
    """Letters in one color with a black edge."""
    im = Image.composite(Image.new("RGB", size, color), Image.new("RGB", size), mask.resize(size, Image.BOX))
    if alpha:
        im.putalpha(grow(mask, edge).resize(size, Image.BOX))
    return im


def origin(old):
    """The words "秘密起源", cut up like the original line.

    The scenes show the three rows of the picture side by side as one line: the last row on the left, the
    middle one next to it, the first one on the right. The words are drawn on that line and cut again.
    """
    size = (326, 28)
    mask = lettering("秘密起源", (69.5, 0, 244.5, 28), size, 800, inset=2, gap=ORIGIN_GAP, face=fonts.TITLE)
    line = grow(mask, 1)
    sheet = {}
    for key, drawn in (("ink", mask), ("edge", line)):
        a = np.asarray(drawn)
        if a[:, round(193.6 * SCALE):round(198 * SCALE)].any() or a[:, :72 * SCALE].any():
            raise SystemExit("build_images: the words of the origin titles lie on a cut")
        out = np.zeros((old.height * SCALE, old.width * SCALE), "uint8")
        for left, right, dx, dy in ((74, 193.6, -71.9, 50.9), (198, 326, -198.1, 13.4)):
            x0, x1, dx, dy = (round(v * SCALE) for v in (left, right, dx, dy))
            out[dy:dy + a.shape[0], x0 + dx:min(x1 + dx, out.shape[1])] = a[:, x0:min(x1, out.shape[1] - dx)]
        sheet[key] = Image.fromarray(out)
    im = Image.composite(Image.new("RGB", old.size, (255, 242, 0)), Image.new("RGB", old.size), sheet["ink"].resize(old.size, Image.BOX))
    if old.mode == "RGBA":
        im.putalpha(sheet["edge"].resize(old.size, Image.BOX))
    return im


def ink(im):
    """Where a picture with yellow words on black, or with transparency, has its words."""
    a = np.asarray(im.convert("RGBA"), int)
    return np.minimum(a[..., 3], a[..., :3].max(2))


def save(im, path):
    """Uncompressed TGA that starts at the bottom, like the game's own files."""
    path.parent.mkdir(parents=True, exist_ok=True)
    w, h = im.size
    data = np.asarray(im)[::-1]
    channels = data.shape[2]
    order = [2, 1, 0] + ([3] if channels == 4 else [])
    head = bytes([0, 0, 2] + [0] * 9) + w.to_bytes(2, "little") + h.to_bytes(2, "little") + bytes([8 * channels, 8 if channels == 4 else 0])
    path.write_bytes(head + data[..., order].tobytes())


def draw(game):
    """Return {path: (original, new picture)}."""
    with zipfile.ZipFile(game / "Data/art.ff") as art, zipfile.ZipFile(game / "Data/cutscenes.ff") as cut:
        def old(archive, name):
            im = Image.open(io.BytesIO(archive.read(name)))
            im.load()
            return im

        result = {}
        for name, words in HEADINGS.items():
            im = old(art, UI + name)
            result[UI + name] = im, heading(im, words)
        for who in ORIGINS:
            name = CUT + who
            im = old(cut, name)
            result[name] = im, origin(im)
        for who in SPLIT:
            names = [CUT + who + "/textures/00_title%s.tga" % side for side in ("left", "right")]
            pair = [old(cut, n) for n in names]
            size = (pair[0].width * 2, pair[0].height)
            whole = Image.new("RGBA", size)
            for i, im in enumerate(pair):
                whole.paste(im.convert("RGBA"), (i * im.width, 0))
            top, bottom = rows(ink(whole), 2)
            box = (top[0], top[1], top[2], (top[3] + bottom[3]) // 2)
            mask = lettering("秘密起源", box, size, 800, inset=3, face=fonts.TITLE)
            new = flat(size, mask, (255, 242, 0), 3, alpha=pair[0].mode == "RGBA")
            for i, (n, im) in enumerate(zip(names, pair)):
                result[n] = im, new.crop((i * im.width, 0, (i + 1) * im.width, im.height))
        for name, word in NOTES.items():
            im = old(cut, CUT + name)
            a = np.asarray(im.convert("RGBA"), int)
            light = a[..., :3].sum(2) > 450
            ys, xs = np.flatnonzero(light.any(1)), np.flatnonzero(light.any(0))
            box = (int(xs[0]), int(ys[0]), int(xs[-1]) + 1, int(ys[-1]) + 1)
            paper = tuple(int(v) for v in np.median(a[..., :3][light], 0))
            new = Image.new("RGB", im.size)
            ImageDraw.Draw(new).rectangle((box[0], box[1], box[2] - 1, box[3] - 1), fill=paper)
            mask = lettering(word, box, im.size, 0, slant=0.15, inset=max(3, (box[3] - box[1]) // 7))
            new.paste((0, 0, 0), (0, 0), mask.resize(im.size, Image.BOX))
            if im.mode == "RGBA":
                # the frame around the paper is opaque as well; outside of it the picture stays transparent
                new.putalpha(im.getchannel("A").point(lambda v: 255 if v > 127 else 0))
            result[CUT + name] = im, new
    return result


def logo(game):
    """Cut the drawing of the logo into the two textures that the main menu puts side by side."""
    sheet = Image.open(catalog.ROOT / "assets/logo.png")
    with zipfile.ZipFile(game / "Data/art.ff") as art:
        halves = [Image.open(io.BytesIO(art.read(n))) for n in LOGO]
    old = np.hstack([np.asarray(im.getchannel("A"), float) for im in halves])
    if sheet.mode != "RGBA" or any(im.mode != "RGBA" for im in halves) or sheet.size != (old.shape[1] * 4, old.shape[0] * 4):
        raise SystemExit("build_images: assets/logo.png has another format")
    # The menu keeps its own shadow and TM sign, so the outline has to stay in its place.
    new = np.asarray(sheet.getchannel("A").resize(old.shape[::-1], Image.BOX), float)
    if np.abs(new - old).mean() > 2:
        raise SystemExit("build_images: the outline of assets/logo.png is not in the place of the old one")
    half = sheet.width // 2
    return {n: sheet.crop((i * half, 0, (i + 1) * half, sheet.height)) for i, n in enumerate(LOGO)}


def preview(pictures, path):
    x = y = line = 0
    sheet = Image.new("RGB", (1400, 2000), (120, 120, 120))
    for old, new in pictures.values():
        if x + old.width * 2 + 16 > sheet.width:
            x, y, line = 0, y + line + 8, 0
        for im in (old.convert("RGBA"), new.convert("RGBA")):
            sheet.paste(im, (x, y), im)
            x += im.width + 4
        x += 12
        line = max(line, old.height)
    sheet.crop((0, 0, sheet.width, y + line)).save(path)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    p.add_argument("--out", type=Path, default=catalog.ROOT / "build" / "package")
    p.add_argument("--preview", type=Path)
    a = p.parse_args()
    pictures = draw(a.game)
    for name, (old, new) in pictures.items():
        if old.size != new.size or old.mode != new.mode:
            raise SystemExit("build_images: %s has another format" % name)
        save(new, a.out / "Data" / name)
    for name, new in logo(a.game).items():
        save(new, a.out / "Data" / name)
    if a.preview:
        preview(pictures, a.preview)
    print("%d pictures" % (len(pictures) + len(LOGO)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
