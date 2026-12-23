"""Check that no Chinese lettering is cut up by the models that show the pictures.

usage: check_shown.py [--game GAME_DIR]

A cut scene seldom shows a texture as a whole. Its models take pieces out of it and put them elsewhere, so
lettering that looks right in the file can fall apart on the screen. For each picture of images.json this
counts the pixels of the lettering where it is cut: one of two neighbours is not shown, or both are shown but
never by the same piece. Lettering that is laid out with "parts" is measured in the texture, as the others are.
"""
import argparse
import collections
import json
import sys
import zipfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import cv2
import numpy as np

import catalog
import nif
import redraw

FINE = 4      # the pieces are drawn this many times larger
LIMIT = 10    # pixels that may be cut anywhere, such as soft borders
WORKERS = 8
ACCEPTED = {  # looked at in the arrangement of the models: name of the texture, pixels, reason
    "dates.tga": (700, "each date is a piece of its own and the lettering fits in it"),
    "text_whoosh!_orange_01.tga": (460, "only the glow around the lettering is cut, as in the original"),
    "11_whosh.tga": (440, "the pieces join on the screen to the line that is drawn"),
    "text_freedom_silver_01.tga": (360, "the characters stand in the pieces of the letters"),
    "so_sign_barber.tga": (240, "the pieces repeat; the lettering is whole in each of them"),
    "so_sign_coffee_03.tga": (220, "both sides of the sign show the same part"),
    "03_thud.tga": (160, "only the first row of the texture is missing"),
    "11_whoosh.tga": (140, "only the glow around the lettering is cut, as in the original"),
    "00_minute.tga": (70, "the pieces join on the screen to the title that is drawn"),
    "law.tga": (50, "lettering on the clothes of a figure; the seam is that of the original"),
    "05_ratta.tga": (40, "the pieces join on the screen to the word that is drawn"),
}


def shapes(game, archive, names, wanted):
    """Which pieces of the wanted textures do these models show?"""
    found = []
    with zipfile.ZipFile(game / "Data" / (archive + ".ff")) as z:
        for name in names:
            data = z.read(name)
            lower = data.lower()
            if not any(t.encode() in lower for t in wanted):
                continue
            for textures, points, places, triangles in nif.Model(data).shapes:
                for t in wanted.intersection(textures):
                    found.append((archive, t, name.lower(), points, places, triangles))
    return found


def pieces(uses):
    """Join the triangles that have an edge in common, on the screen and in the texture."""
    triangles = [(name, points[t], places[t]) for name, points, places, all_ in uses for t in all_]
    parent = list(range(len(triangles)))

    def root(i):
        while parent[i] != i:
            parent[i] = parent[parent[i]]
            i = parent[i]
        return i

    edges = {}
    for i, (name, points, places) in enumerate(triangles):
        corners = [tuple(np.round(points[k], 1) + 0.0) + tuple(np.round(places[k], 2) + 0.0) for k in range(3)]
        for k in range(3):
            key = (name,) + tuple(sorted((corners[k], corners[(k + 1) % 3])))
            if key in edges:
                parent[root(i)] = root(edges[key])
            else:
                edges[key] = i
    groups = collections.defaultdict(list)
    for i, t in enumerate(triangles):
        groups[root(i)].append(t[2])
    return groups.values()


def covered(piece, w, h):
    """Mask of the pixels that a piece shows. Textures repeat."""
    mask = np.zeros((h * FINE, w * FINE), np.uint8)
    for places in piece:
        first = np.floor(places.min(0) + 1e-3).astype(int)
        last = np.minimum(np.maximum(np.ceil(places.max(0) - 1e-3).astype(int), first + 1), first + 4)
        for i in range(first[0], last[0]):
            for j in range(first[1], last[1]):
                corners = ((places - [i, j]) * [w * FINE, h * FINE] * 16).round().astype(np.int32)
                cv2.fillConvexPoly(mask, corners, 1, cv2.LINE_8, 4)
    return mask.reshape(h, FINE, w, FINE).mean((1, 3)) > 0.5


def cut(lettering, masks):
    """Number of places where two neighbouring pixels of the lettering are not shown side by side."""
    shown = np.any(masks, 0)
    h, w = lettering.shape
    n = 0
    for dy, dx in ((0, 1), (1, 0)):
        a, b = np.s_[:h - dy, :w - dx], np.s_[dy:, dx:]
        together = np.zeros((h - dy, w - dx), bool)
        for m in masks:
            together |= m[a] & m[b]
        n += int((lettering[a] & lettering[b] & (shown[a] | shown[b]) & ~together).sum())
    return n


def examine(entry, uses, folder):
    # Only the lettering counts here, not the ground that is repaired below it.
    redraw.erase = redraw.stamp = lambda *a: None
    result = []
    for name, old, new in redraw.redraw(entry, redraw.Game(folder)):
        d = np.abs(np.asarray(new.convert("RGBA")).astype(int) - np.asarray(old.convert("RGBA")).astype(int)).max(2)
        lettering = d > 40
        if not lettering.any():
            continue
        h, w = lettering.shape
        masks = [m for m in (covered(p, w, h) for p in pieces(uses.get(name, []))) if m.any()]
        result.append((name, cut(lettering, masks) if masks else None))
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    a = p.parse_args()
    entries = json.loads((catalog.LOCALE / "images.json").read_text(encoding="utf-8"))["pictures"]
    textures_of = [[n for row in e["textures"] + [e.get("copies", [])] for n in row] for e in entries]
    wanted = {name for names in textures_of for name in names}
    by_file = collections.defaultdict(list)
    for name in wanted:
        archive, path = name.split(":", 1)
        by_file[archive, path.split("/")[-1].lower()].append(name)
    uses = collections.defaultdict(list)
    with ProcessPoolExecutor(WORKERS) as pool:
        jobs = []
        for archive in sorted({k[0] for k in by_file}):
            with zipfile.ZipFile(a.game / "Data" / (archive + ".ff")) as z:
                models = [n for n in z.namelist() if n.lower().endswith(".nif")]
            textures = {t for of, t in by_file if of == archive}
            jobs += [pool.submit(shapes, a.game, archive, models[i::WORKERS * 4], textures) for i in range(WORKERS * 4)]
        for job in jobs:
            for archive, texture, model, *shape in job.result():
                for name in by_file.get((archive, texture), []):
                    # The models of a cut scene take its own textures.
                    scene = name.split(":", 1)[1].lower().split("/textures")[0] + "/"
                    if (archive != "cutscenes" or model.startswith(scene)) and len(uses[name]) < 400:
                        uses[name].append((model, *shape))
        jobs = [pool.submit(examine, e, {n: uses[n] for n in names if n in uses}, a.game)
                for e, names in zip(entries, textures_of)]
        results = [r for job in jobs for r in job.result()]
    failed = unused = 0
    for name, n in results:
        if n is None:
            unused += 1
            print("not shown: " + name)
            continue
        limit, _ = ACCEPTED.get(name.split("/")[-1].lower(), (LIMIT, ""))
        if n > limit:
            failed += 1
            print("FAIL %s: the lettering is cut at %d places" % (name, n))
    print("%d textures with lettering, %d not shown by any model, %d cut" % (len(results), unused, failed))
    if unused == len(results):
        raise SystemExit("check_shown: no models were read")
    return bool(failed)


if __name__ == "__main__":
    sys.exit(main())
