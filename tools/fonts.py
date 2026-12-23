"""Fetch the open font that the Chinese text is drawn with.

usage: fonts.py [--out DIR]

LXGW Marker Gothic is under the SIL Open Font License 1.1 and comes from the Google Fonts repository.
A file that is already present is only checked.
"""
import argparse
import hashlib
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FONT_DIR = ROOT / "build" / "fonts"
BASE = "https://raw.githubusercontent.com/google/fonts/ba5b6e57f9ba58c967fbe54dafb5eaa12fcc77c9/ofl/lxgwmarkergothic/"
FONTS = {
    "LXGWMarkerGothic-Regular.ttf": "e6a55cfd5f18dc393f92670a164397a69242cb4eabe1d3feb5dc22fc4947a8ba",
}
LICENSE = "OFL.txt"
TEXT_FONT = "LXGWMarkerGothic-Regular.ttf"


def fetch(name):
    with urllib.request.urlopen(BASE + name) as answer:
        return answer.read()


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--out", type=Path, default=FONT_DIR)
    a = p.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    for name, digest in FONTS.items():
        path = a.out / name
        data = path.read_bytes() if path.is_file() else fetch(name)
        if hashlib.sha256(data).hexdigest() != digest:
            raise SystemExit("fonts: %s is not the expected version" % name)
        path.write_bytes(data)
    if not (a.out / LICENSE).is_file():
        (a.out / LICENSE).write_bytes(fetch(LICENSE))
    print("%d fonts" % len(FONTS))


if __name__ == "__main__":
    main()
