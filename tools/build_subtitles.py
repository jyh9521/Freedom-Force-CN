"""Write the times of the film captions as a table for the plug-in.

usage: build_subtitles.py [--game GAME_DIR]
"""
import argparse
import json
import sys
from pathlib import Path

import catalog

OUT = catalog.ROOT / "build" / "subtitle_table.h"


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    a = p.parse_args()
    films = json.loads((catalog.LOCALE / "subtitles.json").read_text(encoding="utf-8"))
    known = {e["id"] for e in catalog.load(a.game, "strings")["strings"] if e["disposition"] == "translated"}
    lines = ["// Written by tools/build_subtitles.py", "#pragma once", "",
             "struct FilmCaption { float time; const char* key; };",
             "struct Film { const char* name; const FilmCaption* captions; int count; };", ""]
    for name, entries in films.items():
        times = [t for t, _ in entries]
        if times != sorted(set(times)) or times[0] < 0 or entries[-1][1] != "end":
            raise SystemExit("build_subtitles: the times of %s are wrong" % name)
        for _, key in entries:
            if key != "end" and key not in known:
                raise SystemExit("build_subtitles: %s has no translation" % key)
        lines.append("const FilmCaption FILM_%s[] = {%s};" % (name.upper(), ", ".join('{%.2ff, "%s"}' % (t, k) for t, k in entries)))
    lines += ["", "const Film FILMS[] = {"]
    lines += ['    {"%s", FILM_%s, %d},' % (n, n.upper(), len(e)) for n, e in films.items()] + ["};", ""]
    OUT.parent.mkdir(exist_ok=True)
    OUT.write_text("\n".join(lines), encoding="ascii", newline="\n")
    print("%d films, %d captions" % (len(films), sum(k != "end" for e in films.values() for _, k in e)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
