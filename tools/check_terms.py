"""Compare every translation with the terms in GLOSSARY.md.

usage: check_terms.py [--game GAME_DIR]

An English term that occurs in a text must appear in the translation as one of its Chinese names. Texts in
which another wording is right are listed with the reason in assets/term-exceptions.json.
"""
import argparse
import json
import re
import sys
from pathlib import Path

import catalog

EXCEPTIONS = catalog.ROOT / "assets/term-exceptions.json"
ROW = re.compile(r"^\| (.+?) \| (.+?) \|$")
FULL_NAMES = "## 名称对照"


def terms(path):
    """Yield (pattern, [Chinese names], English) for each row of the glossary.

    "a / b | 甲 / 乙" holds two terms, "x（use）、y" two names of one term, "Name (N)" a term with an abbreviation.
    """
    for line in path.read_text(encoding="utf-8").split(FULL_NAMES)[0].splitlines():
        m = ROW.match(line)
        if not m or m[1] in ("英文", "名称") or set(m[1]) <= {"-"}:
            continue
        english, chinese = m[1].split(" / "), m[2].split(" / ")
        if len(chinese) == 1:
            chinese *= len(english)
        if len(english) == 1:
            english, chinese = [m[1]], ["、".join(chinese)]
        if len(english) != len(chinese):
            raise SystemExit("check_terms: cannot read the row %s" % line)
        for e, c in zip(english, chinese):
            names = [n.split("（")[0].strip() for n in c.split("、")]
            forms = [f.strip(" )") for f in e.split("(")]
            for form in forms:
                body = re.escape(form.lower()).replace(r"\ ", r"[\s-]+").replace("'", "['’]?")
                body = body.replace(r"\-", r"[\s-]*")
                yield re.compile(r"(?<![a-z])%s(?:s|es|'s|s')?(?![a-z])" % body), names, form


def full_names(path):
    """Return {English: Chinese} for the tables of whole names, whose rows are "| English | Chinese | ... |"."""
    names = {}
    for section in path.read_text(encoding="utf-8").split(FULL_NAMES)[1:]:
        for line in section.splitlines():
            cells = [c.strip() for c in line.strip("|").split("|")] if line.startswith("| ") else []
            if len(cells) < 2 or cells[0] == "名称":
                continue
            if names.setdefault(plain(cells[0]), cells[1]) != cells[1]:
                raise SystemExit("check_terms: %s has two translations" % cells[0])
    return names


def plain(text):
    return re.sub(r"[\s.!?:]+$", "", text.strip().lower())


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--game", type=Path, default=catalog.GAME)
    a = p.parse_args()
    known = json.loads(EXCEPTIONS.read_text(encoding="utf-8")) if EXCEPTIONS.exists() else {}
    # longer terms first: "lord dominion" is not also a use of "dominion"
    rows = sorted(terms(catalog.LOCALE / "GLOSSARY.md"), key=lambda r: -len(r[2]))
    whole = full_names(catalog.LOCALE / "GLOSSARY.md")
    found, uses, used = [], 0, set()
    for name in catalog.NAMES:
        english = catalog.english(a.game, name)
        for e in catalog.load(a.game, name)["strings"]:
            if e["disposition"] != "translated":
                continue
            name_key = plain(english[e["id"]][1])
            if name_key in whole and e["text_role"] != "dialogue":
                uses += 1
                key = "%s:%s:%s" % (name, e["id"], name_key)
                if re.sub(r"[。！？：…]+$", "", e["target"].strip()) != whole[name_key]:
                    if key in known:
                        used.add(key)
                    else:
                        found.append((name_key, [whole[name_key]], name, e["id"], english[e["id"]][1], e["target"]))
            source = english[e["id"]][1].lower()
            for pattern, names, form in rows:
                if not pattern.search(source):
                    continue
                source = pattern.sub(lambda m: "#" * len(m[0]), source)
                uses += 1
                if any(n in e["target"] for n in names):
                    continue
                key = "%s:%s:%s" % (name, e["id"], form)
                if key in known:
                    used.add(key)
                else:
                    found.append((form, names, name, e["id"], english[e["id"]][1], e["target"]))
    for key in set(known) - used:
        print("unused exception: %s" % key)
    for form, names, name, key, source, target in sorted(found):
        print("%s -> %s | %s:%s\n    %s\n    %s" % (form, "、".join(names), name, key, source.strip(), target))
    print("%d terms, %d uses, %d accepted exceptions, %d differences" % (len(rows) + len(whole), uses, len(used), len(found)))
    return 1 if found or set(known) - used else 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
