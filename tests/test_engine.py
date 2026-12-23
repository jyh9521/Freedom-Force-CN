"""Run the game's own language, layout and drawing code with the finished plug-in, without starting the game.

usage: test_engine.py --exe FFORCE_EXE [--game GAME_DIR]

--exe is the unwrapped executable of the mouse fix. The tests run with it and with a copy whose seven
changed bytes are the original ones again. The game folder is only read; the files are put together in
build/engine.
"""
import argparse
import json
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEYS = 0x16DF00
KEYS_OLD, KEYS_FIXED = bytes.fromhex("38440a0c0f95c0"), bytes.fromhex("e98de502009090")
sys.path.insert(0, str(ROOT / "tools"))
import catalog  # noqa: E402
import text  # noqa: E402


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--exe", type=Path, required=True)
    p.add_argument("--game", type=Path, default=catalog.GAME)
    a = p.parse_args()
    folder = ROOT / "build" / "engine"
    if folder.exists():
        shutil.rmtree(folder)
    shutil.copytree(ROOT / "build/package/Data/Lang", folder / "Data/Lang")
    shutil.copytree(a.game / "Data/Lang/English", folder / "Data/Lang/English")
    shutil.copy(a.game / "Data/Lang/English/speech.dat", folder / "Data/Lang/Chinese/speech.dat")
    shutil.copy(a.game / "Data/lang.ff", folder / "Data/lang.ff")
    with zipfile.ZipFile(folder / "Data/art.ff", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("Art/library/both.tga", b"packed" * 100)
        z.writestr("Art/library/packed.tga", b"packed" * 100)
    (folder / "Data/Art/library").mkdir(parents=True)
    (folder / "Data/Art/library/both.tga").write_bytes(b"loose")
    shutil.copytree(ROOT / "build/package/Data/Art", folder / "Data/Art", dirs_exist_ok=True)
    lines = []
    for name in catalog.NAMES:
        data = json.loads((catalog.LOCALE / (name + ".json")).read_text(encoding="utf-8"))
        for e in data["strings"]:
            if e["disposition"] == "translated":
                lines.append(name[0].encode() + e["id"].encode() + b"\t" + text.encode(e["target"]))
    (ROOT / "build/texts.txt").write_bytes(b"\n".join(lines))
    program = bytearray(a.exe.read_bytes())
    if program[KEYS:KEYS + 7] != KEYS_FIXED:
        raise SystemExit("test_engine: this executable does not have the mouse fix")
    program[KEYS:KEYS + 7] = KEYS_OLD
    original = ROOT / "build/original.exe"
    original.write_bytes(program)
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    failed = 0
    for exe in (original, a.exe):
        run = subprocess.run([str(ROOT / "build/bin/engine_host.exe"), str(exe), str(a.game), str(ROOT / "build/bin/dinput.dll"),
                              str(ROOT / "build/texts.txt"), str(ROOT / "build/quads.bin"), str(folder)],
                             stdout=subprocess.PIPE, timeout=300)
        print(run.stdout.decode("gb2312", "replace").replace("\r\n", "\n"))
        if run.returncode:
            print("exit code %#x" % (run.returncode & 0xFFFFFFFF))
            failed = 1
    original.unlink()
    return failed


if __name__ == "__main__":
    sys.exit(main())
