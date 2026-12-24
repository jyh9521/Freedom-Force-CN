"""Combine the public translations with the player's own English databases and check them.

usage: catalog.py [--game GAME_DIR]
"""
import argparse
import collections
import hashlib
import json
import re
import sys
from pathlib import Path

import dat
import text
from validate_catalog import validate_catalog

ROOT = Path(__file__).resolve().parent.parent
LOCALE = ROOT / "locales" / "zh-CN"
GAME = Path(r"C:\Program Files (x86)\Steam\steamapps\common\Freedom Force")
NAMES = ("strings", "captions")
PREFIX = {"strings": 0, "captions": 4}  # bytes before the text of a value
LIMIT = {"strings": 341, "captions": 298}  # longest value in the English files
FORMAT = re.compile(r"%[ds]")


def digest(value):
    return hashlib.sha256(value.encode("utf-8")).hexdigest()


def english(game, name):
    """Return {key: (prefix bytes, text)}; the text has no trailing blank."""
    skip = PREFIX[name]
    result = {}
    for key, value in dat.load(Path(game) / "Data/Lang/English" / (name + ".dat")).items():
        if not key.endswith(b"\0") or not value.endswith(b"\0"):
            raise ValueError("%s: %r is not terminated" % (name, key))
        result[key[:-1].decode("ascii")] = (value[:skip], value[skip:-1].decode("cp1252"))
    return result


def load(game, name):
    """Return the catalog with the English source filled in."""
    source = english(game, name)
    data = json.loads((LOCALE / (name + ".json")).read_text(encoding="utf-8"))
    for entry in data["strings"]:
        if entry["id"] not in source:
            raise ValueError("%s: %s is missing from the game" % (name, entry["id"]))
        value = source[entry["id"]][1].rstrip(" ")
        if digest(value) != entry["source_sha256"]:
            raise ValueError("%s: %s differs from the supported version" % (name, entry["id"]))
        entry["source"] = value
        if entry["disposition"] == "keep_source":
            entry["target"] = value
    missing = set(source) - {e["id"] for e in data["strings"]} - {""}
    if missing:
        raise ValueError("%s: no entry for %s" % (name, sorted(missing)[:10]))
    return data


def check(name, data):
    shown = json.loads(json.dumps(data))
    for e in shown["strings"]:  # the sentence rule applies to what the player sees
        if e["disposition"] == "translated":
            e["target"] = FORMAT.sub("x", e["target"])
    errors = validate_catalog(shown)
    for e in data["strings"]:
        if e["disposition"] != "translated":
            continue
        source, target, key = e["source"], e["target"], e["id"]
        if FORMAT.findall(source) != FORMAT.findall(target):
            errors.append(key + ": placeholders differ")
        try:
            size = PREFIX[name] + len(text.encode(target)) + 2
            if size > LIMIT[name]:
                errors.append("%s: %d bytes, the limit is %d" % (key, size, LIMIT[name]))
        except UnicodeEncodeError as problem:
            errors.append("%s: %r is outside GB2312" % (key, problem.object))
        if target != target.strip():
            errors.append(key + ": blank at the start or end")
        if re.search(r"[\u4e00-\u9fff][A-Za-z0-9]|[A-Za-z0-9%][\u4e00-\u9fff]", target):
            errors.append(key + ": no blank between Chinese and Latin text")
        if "—" in target:
            errors.append(key + ": dash, see STYLE.md")
    return errors


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=GAME)
    a = p.parse_args()
    failed = 0
    for name in NAMES:
        data = load(a.game, name)
        errors = check(name, data)
        failed += len(errors)
        for line in errors:
            print("ERROR", line)
        counts = collections.Counter(e["disposition"] for e in data["strings"])
        print("%s: %d entries; %s; errors %d" % (name, len(data["strings"]), ", ".join("%s %d" % c for c in sorted(counts.items())), len(errors)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
