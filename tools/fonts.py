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
SMILEY = "https://github.com/atelier-anchor/smiley-sans/releases/download/v2.0.1/smiley-sans-v2.0.1.zip"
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
FILES.update({
    "ZCOOLQingKeHuangYou-Regular.ttf": (GOOGLE + "zcoolqingkehuangyou/ZCOOLQingKeHuangYou-Regular.ttf", None,
        "54f0c0df4308cd74cd0f2fd3494ae054dbc4a1fd6fa7d71f4807eb4cdd8b4136"),
    "ZCOOLXiaoWei-Regular.ttf": (GOOGLE + "zcoolxiaowei/ZCOOLXiaoWei-Regular.ttf", None,
        "a42b620140f493db42f741351dfbf343c0936d58588ee8004b8b2a218d997ff1"),
    "NotoSerifSC-VF.ttf": (GOOGLE + "notoserifsc/NotoSerifSC%5Bwght%5D.ttf", None,
        "050080d9255a86808f2945bffac582b31ef32bc36411ce29563b4961670c66f9"),
    "MaShanZheng-Regular.ttf": (GOOGLE + "mashanzheng/MaShanZheng-Regular.ttf", None,
        "6d2546bb189c732a8ca29af9e22457b152387d158aa459e4ac2ce1e51788b7fb"),
    "ZhiMangXing-Regular.ttf": (GOOGLE + "zhimangxing/ZhiMangXing-Regular.ttf", None,
        "644e0cae9b40f0b10ab729a01bd32032e3973bac22be3dccae01bf6ae7fde969"),
    "LongCang-Regular.ttf": (GOOGLE + "longcang/LongCang-Regular.ttf", None,
        "e5bf2c3f24ef2327c6f136d8f73e2f9dfdf44896fdbeb35a9515f44777bb91bc"),
    "SmileySans-Oblique.ttf": (SMILEY, "SmileySans-Oblique.ttf",
        "b447d7e781f08bc95c4c9f23ba71ed2b8ebb639aa7184485c71c4ca5afcd25c4"),
})
# The licence texts of each font, in the order in which they are handed on.
LICENSES = {
    "ZCOOL KuaiLe": [(GOOGLE + "zcoolkuaile/OFL.txt", None)],
    "Comic Relief": [(GOOGLE + "comicrelief/OFL.txt", None)],
    "Noto Sans SC": [(GOOGLE + "notosanssc/OFL.txt", None)],
    "ZCOOL QingKe HuangYou": [(GOOGLE + "zcoolqingkehuangyou/OFL.txt", None)],
    "ZCOOL XiaoWei": [(GOOGLE + "zcoolxiaowei/OFL.txt", None)],
    "Noto Serif SC": [(GOOGLE + "notoserifsc/OFL.txt", None)],
    "Ma Shan Zheng": [(GOOGLE + "mashanzheng/OFL.txt", None)],
    "Zhi Mang Xing": [(GOOGLE + "zhimangxing/OFL.txt", None)],
    "Long Cang": [(GOOGLE + "longcang/OFL.txt", None)],
    "Smiley Sans": [("https://raw.githubusercontent.com/atelier-anchor/smiley-sans/v2.0.1/LICENSE", None)],
    "Fusion Pixel": [(PIXEL, n) for n in ("OFL.txt", "LICENSES/ark-pixel/OFL.txt", "LICENSES/cubic-11/OFL.txt",
                                          "LICENSES/galmuri/LICENSE.txt")],
}
COMIC = "ZCOOLKuaiLe-Regular.ttf"      # hand lettering of about the weight of the game's comic font
COMIC_LATIN = "ComicRelief-Bold.ttf"   # its letters and figures
SYSTEM = "FusionPixel-12px.woff"       # pixels, like the game's system font
# For the lettering in pictures
SLAB = "ZCOOLQingKeHuangYou-Regular.ttf"   # heavy, narrow and square, like cut-out poster letters
OBLIQUE = "SmileySans-Oblique.ttf"         # narrow and slanted
THIN = "ZCOOLXiaoWei-Regular.ttf"          # stressed strokes of old shop signs
SERIF = "NotoSerifSC-VF.ttf"               # newspapers and engraved signs; weight 200 to 900
BRUSH = "MaShanZheng-Regular.ttf"          # broad brush
SCRIPT = "ZhiMangXing-Regular.ttf"         # quick brush, for spray paint
PEN = "LongCang-Regular.ttf"               # handwriting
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
