"""Write the Chinese text databases from the public translations and the player's own English files.

usage: build_text.py [--game GAME_DIR] [--out DIR]

The files keep the structure and the keys of the English ones. speech.dat only names the recordings, so
it is not part of the package: the installer copies it from the English folder.
"""
import argparse
import sys
from pathlib import Path

import catalog
import dat
import text

FOLDER = "Data/Lang/Chinese"


def changes(game, name):
    """Return {key: value} for the entries whose text differs from the English one."""
    data = catalog.load(game, name)
    errors = catalog.check(name, data)
    if errors:
        raise SystemExit("build_text: %s: %s" % (name, errors[0]))
    prefix = catalog.english(game, name)
    result = {}
    for e in data["strings"]:
        if e["disposition"] == "translated":
            result[e["id"].encode("ascii") + b"\0"] = prefix[e["id"]][0] + text.encode(e["target"]) + b" \0"
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    p.add_argument("--out", type=Path, default=catalog.ROOT / "build" / "package")
    a = p.parse_args()
    folder = a.out / FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    for name in catalog.NAMES:
        original = (a.game / "Data/Lang/English" / (name + ".dat")).read_bytes()
        wanted = changes(a.game, name)
        written = dat.write(original, wanted)
        old, new = dat.read(original), dat.read(written)
        expected = {**old, **wanted}
        if new != expected or list(new) != list(old):
            raise SystemExit("build_text: %s does not read back" % name)
        (folder / (name + ".dat")).write_bytes(written)
        print("%s.dat: %d entries, %d in Chinese, %d bytes" % (name, len(new), len(wanted), len(written)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
