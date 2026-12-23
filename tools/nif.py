"""Read the shapes and textures of the game's models, NetImmerse 4.0.0.x.

Only what is needed to know which part of a texture a model shows: nodes, triangles, texture coordinates.
"""
import re
import struct

import numpy as np

NAMES = re.compile(rb"(?s)(.)\x00\x00\x00(Ni[A-Z][A-Za-z0-9]+|RootCollisionNode|AvoidNode|Fx\w+|FF\w+)")


class Reader:
    def __init__(self, data, at):
        self.data, self.at = data, at

    def get(self, kinds):
        v = struct.unpack_from("<" + kinds, self.data, self.at)
        self.at += struct.calcsize("<" + kinds)
        return v if len(v) > 1 else v[0]

    def text(self):
        n = self.get("I")
        self.at += n
        return self.data[self.at - n:self.at].decode("latin1")

    def array(self, n, kind="f4"):
        a = np.frombuffer(self.data, "<" + kind, n, self.at)
        self.at += a.nbytes
        return a


class Model:
    """`shapes` lists (textures, vertices, texture coordinates, triangles)."""

    def __init__(self, data):
        self.nodes, self.bodies, self.data, self.properties, self.files, self.flips = {}, {}, {}, {}, {}, {}
        begin = data.index(b"\n") + 9
        blocks = [m for m in NAMES.finditer(data, begin) if 6 <= m[1][0] <= len(m[2])]
        for i, m in enumerate(blocks):
            kind = m[2][:m[1][0]].decode()
            try:
                self.block(i, kind, Reader(data, m.start() + 4 + m[1][0]))
            except (struct.error, ValueError):
                pass  # a block of another layout; the shapes that need it are left out
        self.shapes = []
        inner = {c for _, children in self.nodes.values() for c in children}
        for i in self.nodes:
            if i not in inner:
                self.walk(i, np.zeros(3), np.eye(3), 1.0, [])

    def block(self, i, kind, r):
        if kind in ("NiNode", "NiBillboardNode", "NiTriShape"):
            r.text(), r.get("iiH")
            place = r.array(3), r.array(9).reshape(3, 3), r.get("f")
            r.array(3)
            place += (r.array(r.get("I"), "i4").tolist(),)
            if r.get("I"):
                r.array(16)  # bounding box
            if kind == "NiTriShape":
                self.bodies[i] = place, r.get("i")
            else:
                self.nodes[i] = place, r.array(r.get("I"), "i4").tolist()
        elif kind == "NiTriShapeData":
            n = r.get("H")
            points = r.array(3 * n).reshape(-1, 3) if r.get("I") else None
            if r.get("I"):
                r.array(3 * n)
            r.array(4)
            if r.get("I"):
                r.array(4 * n)
            sets, has = r.get("HI")
            places = [r.array(2 * n).reshape(-1, 2) for _ in range(sets & 63)]
            triangles = r.get("HI")[0]
            if points is not None and places:
                self.data[i] = points, places[0], r.array(3 * triangles, "u2").reshape(-1, 3)
        elif kind == "NiTexturingProperty":
            r.text(), r.get("iiHII")
            if r.get("I"):
                self.properties[i] = r.get("i")
        elif kind == "NiSourceTexture":
            r.text(), r.get("ii")
            if r.get("B"):
                self.files[i] = r.text().replace("\\", "/").split("/")[-1].lower()
        elif kind == "NiFlipController":
            target = r.get("iH4fiIff")[6]
            self.flips[target] = r.array(r.get("I"), "i4").tolist()

    def walk(self, i, move, turn, scale, properties):
        if i not in self.nodes and i not in self.bodies:
            return
        (t, r, s, own), rest = self.nodes.get(i) or self.bodies[i]
        move, turn, scale, properties = move + scale * (turn @ t), turn @ r, scale * s, properties + own
        if i in self.nodes:
            for c in rest:
                self.walk(c, move, turn, scale, properties)
            return
        used = [p for p in properties if p in self.properties]
        if used and rest in self.data:
            names = {self.files.get(f) for f in [self.properties[used[-1]]] + self.flips.get(used[-1], [])} - {None}
            points, places, triangles = self.data[rest]
            self.shapes.append((sorted(names), move + scale * (points @ turn.T), places, triangles))
