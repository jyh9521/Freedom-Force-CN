"""Find out when each sentence of a film is spoken.

usage: time_subtitles.py --words DIR [--game GAME_DIR]

DIR holds one JSON file for each film, made by a speech recognizer from the recording of the film: a list
of [start, end, word], in seconds. The words are aligned with the English script of the game. The result,
locales/zh-CN/subtitles.json, holds only the keys of the texts and their times.
"""
import argparse
import difflib
import json
import re
import sys
from pathlib import Path

import catalog

FILMS = {"start": "int", "end": "end", "Alchemiss": "al", "Eldiablo": "ed", "Eve": "ev", "Law": "lw", "Manbot": "mb",
         "Manowar": "mo", "Mentor": "me", "Minute_Man": "mm", "The_Ant": "an", "The_Bullet": "bl"}
# Shouts and words that the recognizer missed or put elsewhere, timed on a short piece of the recording
FIXED = {
    "Alchemiss": {"ori_al_08": (19.9, 20.3), "ori_al_09": (20.4, 20.9)},
    "Eve": {"ori_ev_11": (39.3, 41.2), "ori_ev_12": (41.4, 42.4), "ori_ev_13": (42.6, 43.2), "ori_ev_16": (43.3, 44.4),
            "ori_ev_17": (47.2, 56.5)},
    "Law": {"ori_lw_27": (132.7, 136.3), "ori_lw_28": (129.9, 132.4)},
}
OUT = catalog.LOCALE / "subtitles.json"
LEAD, HOLD, JOIN = 0.1, 0.6, 1.2  # seconds: shown before the first word, kept after the last one, longest gap that is bridged


def words(text):
    text = re.sub(r"\[[^\]]*\]|\([^)]*\)", " ", text)  # directions for the actors
    return re.findall(r"[a-z0-9']+", text.lower().replace("’", "'"))


def align(script, spoken):
    """Return [(key, start, end, share of its words that were found)] for the script [(key, text)]."""
    want = [(w, n) for n, (_, text) in enumerate(script) for w in words(text)]
    have = [(w, a, b) for a, b, text in spoken for w in words(text)]
    found = {}
    match = difflib.SequenceMatcher(None, [w for w, _ in want], [w for w, _, _ in have], autojunk=False)
    for i, j, size in match.get_matching_blocks():
        for k in range(size):
            found[i + k] = j + k
    result = []
    for n, (key, _) in enumerate(script):
        places = [i for i, (_, m) in enumerate(want) if m == n]
        hits = [i for i in places if i in found]
        if not hits:
            result.append((key, None, None, 0.0))
            continue
        # words at the edges that were heard differently still take their share of the time
        first, last = found[hits[0]] - (hits[0] - places[0]), found[hits[-1]] + (places[-1] - hits[-1])
        before = max((found[i] for i in found if i < places[0]), default=-1)
        after = min((found[i] for i in found if i > places[-1]), default=len(have))
        first, last = max(first, before + 1), min(last, after - 1)
        result.append((key, have[first][1], have[last][2], len(hits) / len(places)))
    return result


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--words", type=Path, required=True)
    p.add_argument("--game", type=Path, default=catalog.GAME)
    a = p.parse_args()
    english = {k: v[1] for k, v in catalog.english(a.game, "strings").items()}
    films = {}
    for film, prefix in FILMS.items():
        script = [(k, english[k]) for k in sorted(english) if re.fullmatch(r"ori_%s_\w+" % prefix, k)]
        spoken = json.loads((a.words / ("o_%s.json" % film)).read_text(encoding="utf-8"))
        lines = align(script, spoken)
        for key, start, end, share in lines:
            if share < 0.75 and key not in FIXED.get(film, {}):
                print("%s %s: %d%% found, %s to %s | %s" % (film, key, share * 100, start, end, english[key]))
        times = {**{k: (s, e) for k, s, e, _ in lines if s is not None}, **FIXED.get(film, {})}
        lines = sorted(((k, *t) for k, t in times.items()), key=lambda line: line[1])
        entries = []
        for n, (key, start, end) in enumerate(lines):
            start = max(0.0, start - LEAD)
            if entries and start <= entries[-1][0]:
                raise SystemExit("%s: %s is out of order" % (film, key))
            entries.append([round(start, 2), key])
            following = lines[n + 1][1] - LEAD if n + 1 < len(lines) else None
            if following is None or following - end > JOIN + HOLD:
                entries.append([round(end + HOLD, 2), "end"])
        films[film] = entries
    OUT.write_text(json.dumps(films, indent=1).replace("[\n   ", "[").replace(",\n   \"", ", \"").replace("\"\n  ]", "\"]") + "\n",
                   encoding="utf-8", newline="\n")
    print("%d films, %d captions" % (len(films), sum(k != "end" for f in films.values() for _, k in f)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
