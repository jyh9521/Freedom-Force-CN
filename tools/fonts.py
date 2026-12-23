"""Fetch the open fonts that the Chinese text is drawn with.

usage: fonts.py [--out DIR]

All of them are under the SIL Open Font License 1.1. A file that is already present is only checked.
"""
import argparse
import hashlib
import io
import urllib.request
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FONT_DIR = ROOT / "build" / "fonts"
GOOGLE = "https://raw.githubusercontent.com/google/fonts/ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9/ofl/"
PIXEL = ("https://github.com/TakWolf/fusion-pixel-font/releases/download/2026.11.10/"
         "fusion-pixel-font-12px-monospaced-ttf.woff-v2026.11.10.zip")
# file: (address, member of the archive, SHA-256)
FILES = {
    "ZCOOLKuaiLe-Regular.ttf": (GOOGLE + "zcoolkuaile/ZCOOLKuaiLe-Regular.ttf", None,
                                "812a6fc1fe54b6d73a419245c32dfeba8aa33104d5be90d1cf6af082007cb71d"),
    "ComicRelief-Bold.ttf": (GOOGLE + "comicrelief/ComicRelief-Bold.ttf", None,
                             "33aee007212b696afd57d50c901135cd723cd188f7ad98f3a1c572ea64e8f0d5"),
    "NotoSansSC-VF.ttf": (GOOGLE + "notosanssc/NotoSansSC%5Bwght%5D.ttf", None,
                          "a3041811a78c361b1de50f953c805e0244951c21c5bd412f7232ef0d899af0da"),
    "FusionPixel-12px.woff": (PIXEL, "fusion-pixel-12px-monospaced-zh_hans.ttf.woff",
                              "f40b40dfca62a65571aee479b750960ff9d24dae86ad59ebfeff81b742fd0c83"),
}
# The licence texts of each font, in the order in which they are handed on.
LICENSES = {
    "ZCOOL KuaiLe": [(GOOGLE + "zcoolkuaile/OFL.txt", None)],
    "Comic Relief": [(GOOGLE + "comicrelief/OFL.txt", None)],
    "Noto Sans SC": [(GOOGLE + "notosanssc/OFL.txt", None)],
    "Fusion Pixel": [(PIXEL, n) for n in ("OFL.txt", "LICENSES/ark-pixel/OFL.txt", "LICENSES/cubic-11/OFL.txt",
                                          "LICENSES/galmuri/LICENSE.txt")],
}
COMIC = "ZCOOLKuaiLe-Regular.ttf"      # hand lettering of about the weight of the game's comic font
COMIC_LATIN = "ComicRelief-Bold.ttf"   # its letters and figures
SYSTEM = "FusionPixel-12px.woff"       # pixels, like the game's system font
TITLE = "NotoSansSC-VF.ttf"            # even strokes, for the titles set in a geometric sans; weight 100 to 900

_cache = {}


def fetch(url, member):
    if url not in _cache:
        with urllib.request.urlopen(url) as answer:
            _cache[url] = answer.read()
    if member is None:
        return _cache[url]
    with zipfile.ZipFile(io.BytesIO(_cache[url])) as archive:
        return archive.read(member)


def license_path(folder, name):
    return folder / (name.replace(" ", "") + "-license.txt")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--out", type=Path, default=FONT_DIR)
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    for name, (url, member, digest) in FILES.items():
        path = a.out / name
        data = path.read_bytes() if path.is_file() else fetch(url, member)
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit("fonts: %s is not the expected version" % name)
        path.write_bytes(data)
    for name, parts in LICENSES.items():
        path = license_path(a.out, name)
        if not path.is_file():
            path.write_bytes(b"\r\n\r\n".join(fetch(*part).strip() for part in parts) + b"\r\n")
    print("%d fonts" % len(FILES))


if __name__ == "__main__":
    main()
