"""Redraw the lettering of the game's pictures in Chinese, as described in locales/zh-CN/images.json.

usage: redraw.py [--game GAME_DIR] [--out DIR] [--only TEXT] [--preview PNG]

The description names pictures of the game, the places where lettering is taken away and the Chinese
lettering that takes its place. The pictures themselves are read from the installed game.

A picture has these keys:
  textures  rows of "archive:path"; several of them are joined to one picture and taken apart again
  parts     for lettering that is cut up inside of the texture: "size" of the whole and "parts", each one
            [x, y, width, height, x in the whole, y in the whole]
  copies    other textures with the same content, for a picture of one texture
  steps     what is done, in this order:
    clear   start with an empty picture instead of the old one
    erase   polygon [x, y, ...]; "ink" takes away only pixels near one of these colors ("near" is the
            distance), "keep" the others, "apart": [size, difference] those that differ from their
            surroundings, "grow" widens the place; "fill" is a color, "inpaint", "gradient" (even
            shades from edge to edge; lines and shapes next to it whose colors are in "avoid"
            do not count),
            "snap" after "inpaint" brings each pixel to the nearest of these flat colors,
            "patches" (drawing, put together from pieces within "reach" that have
            no "ink" and none of the colors in "avoid"), "rows" or "columns" (blend between the two borders), "none", [dx, dy] to copy from there, or a list of
            tones for a ground of several flat colors with sharp borders: {"tone": color, "shape": polygon},
            the first one without a shape; each takes its shades from the pixels of its color around it.
            {"tone": color, "line": points, "width": width} draws a line of ink
            and "flat": true fills a shape with the color itself
            "except": polygons that stay as they are
    stamp   polygon of the old picture that is put on top again, moved by "by": [dx, dy]; "flip": y turns it over at that row
    text    the lettering; see Lettering below
"""
import argparse
import io
import json
import sys
import zipfile
from concurrent.futures import ProcessPoolExecutor
from functools import partial
from pathlib import Path

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

import build_images
import catalog
import fonts

S = 4     # the lettering is drawn this many times larger
EM = 300  # size of the characters before they are brought into place
FACES = {"comic": fonts.COMIC, "sans": fonts.TITLE, "slab": fonts.SLAB, "oblique": fonts.OBLIQUE, "thin": fonts.THIN,
         "serif": fonts.SERIF, "brush": fonts.BRUSH, "script": fonts.SCRIPT, "pen": fonts.PEN, "latin": fonts.COMIC_LATIN}


def color(text):
    return np.array([int(text[i:i + 2], 16) for i in (1, 3, 5)], float)


class Game:
    def __init__(self, folder):
        self.folder, self.archives = folder, {}

    def read(self, name):
        archive, path = name.split(":", 1)
        if archive not in self.archives:
            self.archives[archive] = zipfile.ZipFile(self.folder / "Data" / (archive + ".ff"))
        return self.archives[archive].read(path)

    def picture(self, name):
        im = Image.open(io.BytesIO(self.read(name)))
        im.load()
        return im


def polygon(points, size):
    """Mask of a polygon, or of the box left, top, right, bottom."""
    if len(points) == 4:
        l, t, r, b = points
        points = [l, t, r - 1, t, r - 1, b - 1, l, b - 1]
    mask = Image.new("L", size)
    ImageDraw.Draw(mask).polygon([tuple(points[i:i + 2]) for i in range(0, len(points), 2)], fill=255)
    return np.asarray(mask) > 0


def disc(radius):
    n = int(np.ceil(radius))
    y, x = np.mgrid[-n:n + 1, -n:n + 1]
    return (x * x + y * y <= (radius + 0.3) ** 2).astype("uint8")


def near(rgb, inks, distance):
    return np.min([np.abs(rgb - color(i)).max(2) for i in inks], 0) <= distance


def tones(picture, mask, parts):
    """The ground below the lettering, put together from flat areas of color."""
    height, width = mask.shape
    covers = []
    for part in parts:
        if "shape" in part or "line" in part:
            large = Image.new("L", (width * S, height * S))
            points = [v * S for v in part.get("shape") or part["line"]]
            points = [tuple(points[i:i + 2]) for i in range(0, len(points), 2)]
            if "shape" in part:
                ImageDraw.Draw(large).polygon(points, fill=255)
            else:
                ImageDraw.Draw(large).line(points, fill=255, width=round(part["width"] * S), joint="curve")
            covers.append(np.asarray(large.resize((width, height), Image.BOX), float) / 255)
        else:
            covers.append(np.ones((height, width)))
    result = np.zeros((height, width, 3))
    for n, part in enumerate(parts):
        if "line" in part or part.get("flat"):
            result += (color(part["tone"]) - result) * covers[n][..., None]
            continue
        own = covers[n].copy()
        for later in covers[n + 1:]:
            own *= 1 - later
        source = (own > 0.99) & ~mask & (picture[..., 3] > 250) & near(picture[..., :3], [part["tone"]], part.get("near", 100))
        shade, weight = color(part["tone"]) * 1e-6, 1e-6
        for reach, share in ((3, 1), (10, 1e-2), (40, 1e-4)):  # the closest pixels count most
            w = cv2.GaussianBlur(source.astype(float), (0, 0), reach) * share
            shade = shade + cv2.GaussianBlur(picture[..., :3] * source[..., None], (0, 0), reach) * share
            weight = weight + w[..., None]
        cover = covers[n][..., None]
        result = result * (1 - cover) + shade / weight * cover
    return result


def gradient(im, mask):
    """Fill the mask with the smoothest shades that meet the picture at its border."""
    ys, xs = np.nonzero(mask)
    part = np.s_[max(0, ys.min() - 2):ys.max() + 3, max(0, xs.min() - 2):xs.max() + 3]
    result, hole = im.astype("float32").copy(), mask[part][..., None]
    known = result[part]
    # start from ever wider averages of what is known, then let the shades settle
    weight = (~hole).astype("float32")
    total, amount = known * weight, weight[..., 0]
    start, left = np.zeros_like(known), hole[..., 0].copy()
    size = 3
    while left.any():
        sums, count = cv2.blur(total, (size, size)), cv2.blur(amount, (size, size))
        now = left & (count > 1e-4)
        start[now] = sums[now] / count[now][:, None]
        left &= ~now
        size = size * 2 + 1
    now = np.where(hole, start, known)
    kernel = np.array([[0, 1, 0], [1, 0, 1], [0, 1, 0]], "float32") / 4
    for _ in range(3000):
        now = np.where(hole, cv2.filter2D(now, -1, kernel, borderType=cv2.BORDER_REPLICATE), known)
    result[part] = now
    return result


def patches(picture, mask, reach, size, letters):
    """Continue the drawing around the mask into it with pieces of the drawing, strong lines first."""
    half = size // 2
    ys, xs = np.nonzero(mask)
    pad = 2 * reach + size
    top, left = max(0, ys.min() - pad), max(0, xs.min() - pad)
    part = np.s_[top:ys.max() + pad + 1, left:xs.max() + pad + 1]
    im = np.clip(picture[part][..., :3], 0, 255).astype("float32")
    hole = mask[part].copy()
    height, width = hole.shape
    trust = (~hole).astype("float32")
    # a piece may come from any place without a hole, without lettering and without transparency
    usable = cv2.erode((~hole & ~letters[part] & (picture[part][..., 3] > 250)).astype("uint8"), np.ones((size, size), "uint8"), borderValue=0) > 0
    im[hole] = 0
    kernel = np.ones((3, 3), "uint8")
    while hole.any():
        grey = im.mean(2)
        inside = cv2.dilate(hole.astype("uint8"), kernel) > 0
        slope = np.hypot(cv2.Sobel(grey, cv2.CV_32F, 1, 0), cv2.Sobel(grey, cv2.CV_32F, 0, 1))
        slope[inside] = 0
        rank = cv2.blur(trust, (size, size)) * (cv2.dilate(slope, np.ones((size, size), "uint8")) + 40)
        front = hole & (cv2.dilate((~hole).astype("uint8"), kernel) > 0)
        y, x = np.unravel_index(np.argmax(np.where(front, rank, -1)), rank.shape)
        y, x = min(max(y, half), height - half - 1), min(max(x, half), width - half - 1)
        spot = np.s_[y - half:y + half + 1, x - half:x + half + 1]
        known = (~hole[spot]).astype("float32")
        far = reach
        while True:  # look farther away when everything nearby is lettering
            y0, x0 = max(half, y - far), max(half, x - far)
            y1, x1 = min(height - half, y + far + 1), min(width - half, x + far + 1)
            if usable[y0:y1, x0:x1].any():
                break
            if far > height + width:
                raise SystemExit("redraw: nothing to continue the drawing with")
            far *= 2
        window = im[y0 - half:y1 + half, x0 - half:x1 + half]
        cost = cv2.matchTemplate(window, im[spot], cv2.TM_SQDIFF, mask=np.repeat(known[..., None], 3, 2))
        gy, gx = np.mgrid[y0:y1, x0:x1]
        cost = np.where(usable[y0:y1, x0:x1], cost / max(1, known.sum()) + 0.5 * np.hypot(gy - y, gx - x), np.inf)
        v, u = np.unravel_index(np.argmin(cost), cost.shape)
        piece = im[y0 + v - half:y0 + v + half + 1, x0 + u - half:x0 + u + half + 1].copy()
        new = hole[spot].copy()
        im[spot][new] = piece[new]
        trust[spot][new] = trust[spot][~new].mean() * 0.9 if (~new).any() else 0
        hole[spot] = False
    result = picture[..., :3].copy()
    result[part][mask[part]] = im[mask[part]]
    return result


def erase(picture, step):
    """Take lettering out of the picture (height, width, RGBA as float)."""
    height, width = picture.shape[:2]
    area = polygon(step["erase"], (width, height))
    mask = area
    if "ink" in step:
        mask = area & near(picture[..., :3], step["ink"], step.get("near", 60))
    if "keep" in step:
        mask = mask & ~near(picture[..., :3], step["keep"], step.get("near", 60))
    if "apart" in step:
        kernel, difference = step["apart"]
        im = np.clip(picture[..., :3], 0, 255).astype("uint8")
        mask = mask & (np.abs(cv2.medianBlur(im, kernel).astype(float) - picture[..., :3]).max(2) > difference)
    for points in step.get("except", []):
        mask = mask & ~polygon(points, (width, height))
    if step.get("grow"):
        mask = cv2.dilate(mask.astype("uint8"), disc(step["grow"])) > 0
        mask &= area
    fill = step.get("fill", "inpaint")
    if fill == "none":
        picture[mask] = 0
    elif isinstance(fill, list) and isinstance(fill[0], dict):
        picture[mask, :3] = tones(picture, mask, fill)[mask]
    elif isinstance(fill, list):
        moved = np.roll(picture, (-fill[1], -fill[0]), (0, 1))
        picture[mask] = moved[mask]
    elif fill == "gradient":
        beside = cv2.dilate(mask.astype("uint8"), disc(6)) > 0
        other = near(picture[..., :3], step["avoid"], step.get("near", 60)) if "avoid" in step else mask
        picture[mask, :3] = gradient(picture[..., :3], mask | beside & other)[mask]
    elif fill == "patches":
        picture[..., :3] = patches(
            picture, mask, step.get("reach", 45), step.get("piece", 9),
            near(picture[..., :3], step.get("ink", []) + step.get("avoid", ["#ff00ff"]), step.get("near", 60)))
    elif fill.startswith("#"):
        picture[mask, :3] = color(fill)
    elif fill in ("rows", "columns"):
        view, holes = (picture, mask) if fill == "rows" else (picture.swapaxes(0, 1), mask.T)
        for line, hole in zip(view, holes):
            if hole.any() and not hole.all():
                x = np.arange(len(hole))
                for c in range(4):
                    line[hole, c] = np.interp(x[hole], x[~hole], line[~hole, c])
    else:
        im = np.clip(picture[..., :3], 0, 255).astype("uint8")
        picture[..., :3][mask] = cv2.inpaint(im, mask.astype("uint8"), step.get("radius", 4), cv2.INPAINT_TELEA)[mask]
        if step.get("smooth"):
            soft = cv2.GaussianBlur(picture[..., :3], (0, 0), step["smooth"])
            picture[..., :3][mask] = soft[mask]
        if "snap" in step:
            flat = np.array([color(c) for c in step["snap"]])
            soft = cv2.GaussianBlur(picture[..., :3], (0, 0), 1.0)[mask]
            picture[..., :3][mask] = flat[np.linalg.norm(soft[:, None] - flat, axis=2).argmin(1)]
    if step.get("grain"):
        noise = np.random.default_rng(1).normal(0, step["grain"], (height, width, 1))
        picture[..., :3][mask] = np.clip(picture[..., :3] + noise, 0, 255)[mask]


def glyph(char, face, weight):
    """Mask of one character without empty borders, and its place above and below the line."""
    font = ImageFont.truetype(str(fonts.FONT_DIR / FACES[face]), EM)
    if face in ("sans", "serif"):
        font.set_variation_by_axes([weight or (900 if face == "sans" else 700)])
        weight = 0
    im = Image.new("L", (EM * 2, EM * 2))
    ImageDraw.Draw(im).text((EM // 2, EM * 7 // 5), char, 255, font, anchor="ls", stroke_width=weight or 0, stroke_fill=255)
    left, top, right, bottom = im.getbbox()
    return np.asarray(im.crop((left, top, right, bottom))), top, bottom


def smooth_noise(rng, shape, cell):
    small = rng.normal(0, 1, (shape[0] // cell + 3, shape[1] // cell + 3)).astype("float32")
    return cv2.resize(small, (shape[1], shape[0]), interpolation=cv2.INTER_CUBIC)


class Lettering:
    """One line of characters.

    text, font, weight     what is drawn; "sans" and "serif" have weights up to 900, the others get thicker
    ascii                  another font for letters and digits
    box or quad            place: left, top, right, bottom, or the four corners from the top left, clockwise
    vertical               characters below each other
    mirror                 lettering that is seen from behind
    gap                    space between characters, as part of their height
    stretch                how much wider than their natural shape the characters may become: 1.25, "slab" 1.6
    lean                   slant to the right
    turn                   the most a character is turned, in degrees; "hop" moves, "size" shrinks it at random
    rise                   characters grow from this part of the height to the full one, or the other way with < 0
    rough                  unevenness of the edges
    fill                   a color, colors from top to bottom, or "old": the colors of the old lettering, whose
                           pixels are found with "ink" and "near"
    edge, shadow, glow     [color, width], [color, dx, dy], [color, width]; edge2 is a second edge around the first
    opacity                of the whole lettering
    blur                   softens the lettering
    """

    def __init__(self, step, old):
        self.step, self.old = step, old
        self.size = old.shape[1], old.shape[0]

    def line(self):
        """Mask of the line, all characters upright side by side, and the wanted share of the place."""
        s = self.step
        rng = np.random.default_rng(s.get("seed", len(s["text"]) * 7 + ord(s["text"][0])))
        turn, hop, shrink = s.get("turn", 0), s.get("hop", 0), s.get("size", 0)
        gap = s.get("gap", 0.06) * EM
        faces = [s["ascii"] if "ascii" in s and c.isascii() else s.get("font", "comic") for c in s["text"]]
        parts = [glyph(c, face, s.get("weight", 0)) if c.strip() else None for c, face in zip(s["text"], faces)]
        top = min(p[1] for p in parts if p)
        bottom = max(p[2] for p in parts if p)
        high = bottom - top
        count = len(parts)
        placed, at = [], 0
        for n, (char, p) in enumerate(zip(s["text"], parts)):
            if p is None:
                at += EM * s.get("space", 0.35)
                continue
            m, y0, y1 = p
            scale = 1 - shrink * rng.random()
            if s.get("rise"):
                part = n / max(1, count - 1)
                scale *= s["rise"] + (1 - s["rise"]) * part if s["rise"] > 0 else 1 - (1 + s["rise"]) * part
            wide = max(1, round(m.shape[1] * scale))
            tall = max(1, round(m.shape[0] * scale))
            m = cv2.resize(m, (wide, tall), interpolation=cv2.INTER_AREA)
            angle = turn * rng.uniform(-1, 1)
            if angle:
                pad = int(max(wide, tall) * 0.3)
                m = cv2.copyMakeBorder(m, pad, pad, pad, pad, cv2.BORDER_CONSTANT)
                m = cv2.warpAffine(m, cv2.getRotationMatrix2D((m.shape[1] / 2, m.shape[0] / 2), angle, 1), (m.shape[1], m.shape[0]))
                ys, xs = np.flatnonzero(m.max(1) > 40), np.flatnonzero(m.max(0) > 40)
                m = m[ys[0]:ys[-1] + 1, xs[0]:xs[-1] + 1]
            if s.get("vertical"):
                placed.append((m, 0, at))
                at += m.shape[0] + gap
            else:
                y = (y0 - top) * scale + (high - high * scale) * (0.5 if not s.get("rise") else 1) + hop * high * rng.uniform(-1, 1)
                placed.append((m, at, y))
                at += m.shape[1] + gap
        if s.get("vertical"):
            width = max(m.shape[1] for m, _, _ in placed)
            placed = [(m, (width - m.shape[1]) / 2, y) for m, _, y in placed]
        up = min(y for _, _, y in placed)
        out = np.zeros((int(max(y - up + m.shape[0] for m, _, y in placed)) + 2, int(max(x + m.shape[1] for m, x, _ in placed)) + 2), "uint8")
        for m, x, y in placed:
            y, x = int(y - up), int(x)
            spot = out[y:y + m.shape[0], x:x + m.shape[1]]
            np.maximum(spot, m, out=spot)
        if s.get("rough"):
            pad = 30
            out = cv2.copyMakeBorder(out, pad, pad, pad, pad, cv2.BORDER_CONSTANT)
            y, x = np.mgrid[:out.shape[0], :out.shape[1]].astype("float32")
            k = s["rough"] * EM * 0.03
            out = cv2.remap(out, x + k * smooth_noise(rng, out.shape, 14), y + k * smooth_noise(rng, out.shape, 14), cv2.INTER_LINEAR)
            ys, xs = np.flatnonzero(out.max(1) > 40), np.flatnonzero(out.max(0) > 40)
            out = out[ys[0]:ys[-1] + 1, xs[0]:xs[-1] + 1]
        return np.ascontiguousarray(out[:, ::-1]) if s.get("mirror") else out

    def mask(self):
        s = self.step
        line = self.line()
        if "quad" in s:
            q = np.array(s["quad"], float).reshape(4, 2)
        else:
            l, t, r, b = s["box"]
            q = np.array([[l, t], [r, t], [r, b], [l, b]], float)
        wide = (np.linalg.norm(q[1] - q[0]) + np.linalg.norm(q[2] - q[3])) / 2
        tall = (np.linalg.norm(q[3] - q[0]) + np.linalg.norm(q[2] - q[1])) / 2
        most = s.get("stretch", 1.6 if s.get("font") == "slab" else 1.25)
        shape = line.shape[1] / line.shape[0]
        room = wide / tall
        x0, x1, y0, y1 = 0.0, 1.0, 0.0, 1.0
        if room > shape * most:       # the place is wider than the line can become
            part = shape * most / room
            side = {"left": 0, "right": 1}.get(s.get("align"), 0.5)
            x0 = (1 - part) * side
            x1 = x0 + part
        least = 1 / s.get("squeeze", most)
        if room < shape * least:      # or too narrow
            part = room / (shape * least)
            y0, y1 = (1 - part) / 2, (1 + part) / 2
        lean = s.get("lean", 0) * (y1 - y0) * tall / wide
        inner = np.array([[x0 + lean, y0], [x1, y0], [x1 - lean, y1], [x0, y1]], "float32")
        unit = np.array([[0, 0], [1, 0], [1, 1], [0, 1]], "float32")
        to = cv2.getPerspectiveTransform(unit, (q * S).astype("float32"))
        place = cv2.perspectiveTransform(inner[None], to)[0]
        h, w = line.shape
        m = cv2.getPerspectiveTransform(np.array([[0, 0], [w, 0], [w, h], [0, h]], "float32"), place)
        # shrinking a lot needs more than bilinear reading
        factor = max(1, min(w / max(1, np.ptp(place[:, 0])), h / max(1, np.ptp(place[:, 1]))))
        if factor > 1.5:
            line = cv2.GaussianBlur(line, (0, 0), 0.45 * factor)
        out = cv2.warpPerspective(line, m, (self.size[0] * S, self.size[1] * S), flags=cv2.INTER_LINEAR)
        return out, place

    def fill(self, place):
        s = self.step
        want = s.get("fill", "old")
        width, height = self.size[0] * S, self.size[1] * S
        if want == "old":
            rgb = self.old[..., :3]
            good = self.old[..., 3] > 200
            if "ink" in s:
                good &= near(rgb, s["ink"], s.get("near", 70))
            else:
                good &= rgb.max(2) > 90
            if "from" in s:
                l, t, r, b = s["from"]
                inside = np.zeros_like(good)
                inside[t:b, l:r] = True
                good &= inside
            core = cv2.erode(good.astype("uint8"), disc(1)) > 0
            good = core if core.sum() > 30 else good
            if not good.any():
                raise SystemExit("redraw: no old lettering found for " + s["text"])
            _, labels = cv2.distanceTransformWithLabels((~good).astype("uint8"), cv2.DIST_L2, 5, labelType=cv2.DIST_LABEL_PIXEL)
            table = np.zeros((labels.max() + 1, 3))
            table[labels[good]] = rgb[good]
            spread = cv2.GaussianBlur(cv2.medianBlur(table[labels].astype("uint8"), 5), (0, 0), 1.2)
            return cv2.resize(spread, (width, height), interpolation=cv2.INTER_LINEAR).astype(float)
        stops = [color(c) for c in ([want] if isinstance(want, str) else want)]
        if len(stops) == 1:
            return np.broadcast_to(stops[0], (height, width, 3))
        # along the line from the upper to the lower border
        a, b = (place[0] + place[1]) / 2, (place[2] + place[3]) / 2
        along = b - a
        y, x = np.mgrid[:height, :width]
        t = np.clip(((x - a[0]) * along[0] + (y - a[1]) * along[1]) / (along @ along), 0, 1)
        return np.stack([np.interp(t, np.linspace(0, 1, len(stops)), [c[i] for c in stops]) for i in range(3)], 2)

    def layers(self):
        """(color, mask from 0 to 1) from the lowest to the highest one, at S times the size."""
        s = self.step
        mask, place = self.mask()
        body = mask
        for key in ("edge", "edge2"):
            if key in s:
                name, width = s[key]
                body = cv2.dilate(body, disc(width * S))
        out = []
        if "glow" in s:
            name, width = s["glow"]
            soft = cv2.GaussianBlur(cv2.dilate(body, disc(width * S / 2)), (0, 0), width * S / 2)
            out.append((color(name), soft / 255.0))
        if "shadow" in s:
            name, dx, dy = s["shadow"]
            steps = max(1, round(max(abs(dx), abs(dy)) * S))
            long = body.copy() * 0
            for i in range(steps + 1):
                m = np.float32([[1, 0, dx * S * i / steps], [0, 1, dy * S * i / steps]])
                long = np.maximum(long, cv2.warpAffine(body, m, body.shape[::-1]))
            if "shadow_edge" in s:
                edge, width = s["shadow_edge"]
                out.append((color(edge), cv2.dilate(long, disc(width * S)) / 255.0))
            out.append((color(name), long / 255.0))
        if "edge2" in s:
            out.append((color(s["edge2"][0]), body / 255.0))
        if "edge" in s:
            out.append((color(s["edge"][0]), cv2.dilate(mask, disc(s["edge"][1] * S)) / 255.0))
        out.append((self.fill(place), mask / 255.0))
        if s.get("blur"):
            out = [(c, cv2.GaussianBlur(m, (0, 0), s["blur"] * S)) for c, m in out]
        return [(c, m * s.get("opacity", 1)) for c, m in out]


def compose(picture, step, old):
    height, width = picture.shape[:2]
    alpha = np.repeat(np.repeat(picture[..., 3:] / 255, S, 0), S, 1)
    rgb = np.repeat(np.repeat(picture[..., :3], S, 0), S, 1) * alpha
    for paint, mask in Lettering(step, old).layers():
        mask = mask[..., None]
        rgb = paint * mask + rgb * (1 - mask)
        alpha = mask + alpha * (1 - mask)
    touched = np.asarray(alpha)
    rgb = rgb.reshape(height, S, width, S, 3).mean((1, 3))
    alpha = touched.reshape(height, S, width, S, 1).mean((1, 3))
    solid = alpha > 0.002
    edge = color(step["edge"][0]) if "edge" in step else picture[..., :3]
    picture[..., :3] = np.where(solid, rgb / np.maximum(alpha, 0.002), np.where(picture[..., 3:] > 0, picture[..., :3], edge))
    picture[..., 3:] = alpha * 255


def stamp(picture, step, old):
    height, width = picture.shape[:2]
    dx, dy = step.get("by", [0, 0])
    turn = -1 if "flip" in step else 1
    part = old * polygon(step["stamp"], (width, height))[..., None]
    part = cv2.warpAffine(part, np.float32([[1, 0, dx], [0, turn, dy + 2 * step.get("flip", 0)]]), (width, height), flags=cv2.INTER_NEAREST)
    top, below = part[..., 3:] / 255, picture[..., 3:] / 255
    alpha = top + below * (1 - top)
    mixed = (part[..., :3] * top + picture[..., :3] * below * (1 - top)) / np.maximum(alpha, 0.002)
    picture[..., :3] = np.where(top > 0, mixed, picture[..., :3])
    picture[..., 3:] = alpha * 255


def redraw(entry, game):
    """Return [(texture, old picture, new picture)]."""
    grid = entry["textures"]
    ims = [[game.picture(t) for t in row] for row in grid]
    whole = np.vstack([np.hstack([np.asarray(im.convert("RGBA"), float) for im in row]) for row in ims])
    sheet = whole
    if "parts" in entry:
        width, height = entry["size"]
        whole = np.zeros((height, width, 4))
        for x, y, w, h, to_x, to_y in entry["parts"]:
            whole[to_y:to_y + h, to_x:to_x + w] = sheet[y:y + h, x:x + w]
    old = whole.copy()
    for step in entry["steps"]:
        if "clear" in step:
            whole = np.zeros_like(whole)
        elif "erase" in step:
            erase(whole, step)
        elif "stamp" in step:
            stamp(whole, step, old)
        else:
            compose(whole, step, old)
    if "parts" in entry:
        if any("clear" in step for step in entry["steps"]):
            sheet = np.zeros_like(sheet)
        for x, y, w, h, to_x, to_y in entry["parts"]:
            sheet[y:y + h, x:x + w] = whole[to_y:to_y + h, to_x:to_x + w]
        whole = sheet
    new = Image.fromarray(np.clip(whole.round(), 0, 255).astype("uint8"), "RGBA")
    out, y = [], 0
    for names, row in zip(grid, ims):
        x = 0
        for name, im in zip(names, row):
            part = new.crop((x, y, x + im.width, y + im.height))
            out.append((name, im, part if im.mode == "RGBA" else part.convert("RGB")))
            x += im.width
        y += row[0].height
    for name in entry.get("copies", []):
        if game.picture(name).tobytes() != ims[0][0].tobytes():
            raise SystemExit("redraw: %s is not a copy" % name)
        out.append((name, ims[0][0], out[0][2]))
    return out


def one(folder, entry):
    return redraw(entry, Game(folder))


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    p.add_argument("--out", type=Path, default=catalog.ROOT / "build" / "pictures")
    p.add_argument("--only", help="part of the name of the textures")
    p.add_argument("--preview", type=Path)
    a = p.parse_args()
    entries = json.loads((catalog.LOCALE / "images.json").read_text(encoding="utf-8"))["pictures"]
    entries = [e for e in entries if not a.only or any(a.only in t for row in e["textures"] for t in row)]
    done = {}
    with ProcessPoolExecutor(8) as pool:
        results = list(pool.map(partial(one, a.game), entries)) if len(entries) > 1 else [one(a.game, e) for e in entries]
    for result in results:
        for name, old, new in result:
            if name in done:
                raise SystemExit("redraw: %s is described twice" % name)
            done[name] = old, new
            archive, path = name.split(":", 1)
            build_images.save(new, a.out / archive / path)
    if a.preview:
        build_images.preview(done, a.preview)
    print("%d pictures" % len(done))
    return 0


if __name__ == "__main__":
    sys.exit(main())
