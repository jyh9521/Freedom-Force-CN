"""Pack the translation into a single-file installer and test its file operations.

usage: build_installer.py --version TEXT [--fix FIX_ZIP] [--game GAME_DIR] [--gog GAME_DIR]

Needs build/package from build_font.py, build_text.py, build_subtitles.py and build_images.py, build/pictures
from redraw.py, build/bin/dinput.dll from build_plugin.ps1 and the MSVC x86 build tools. FIX_ZIP is
freedom_force_mouse_fix.zip; only its open source d3d8.dll goes into the installer. Of the pictures from
redraw.py the installer holds the difference to the game's own ones, which are read from the game when it is
installed. The finished package is also installed into a temporary folder that holds copies of
the files the installer reads, from the Steam version in --game and from the GOG version in --gog.
"""
import argparse
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import zipfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw

import build_font
import catalog
import draw_installer
import fonts

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "src/installer"
WORK = ROOT / "build/installer"
PACKAGE = ROOT / "build/package"
PICTURES = ROOT / "build/pictures"
VSWHERE = Path(os.environ.get("ProgramFiles(x86)", "")) / "Microsoft Visual Studio/Installer/vswhere.exe"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def icon(path):
    """A white star on a red and blue shield."""
    s = 256
    image = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(image)
    shield = [(20, 24), (236, 24), (236, 130), (200, 196), (128, 246), (56, 196), (20, 130)]
    d.polygon(shield, fill=(178, 28, 36, 255))
    d.polygon([(20, 24), (236, 24), (236, 104), (20, 104)], fill=(24, 62, 140, 255))
    d.line(shield + shield[:2], fill=(240, 180, 40, 255), width=14, joint="curve")
    star = [(128, 52), (146, 106), (202, 106), (157, 139), (174, 192), (128, 160), (82, 192), (99, 139), (54, 106), (110, 106)]
    d.polygon(star, fill=(255, 255, 255, 255))
    image.save(path, sizes=[(n, n) for n in (16, 20, 24, 32, 48, 64, 128, 256)])


def cabinet(files, target):
    ddf = target.with_suffix(".ddf")
    ddf.write_text("\n".join((
        ".Set CabinetNameTemplate=" + target.name, '.Set DiskDirectoryTemplate="%s"' % target.parent, ".Set MaxDiskSize=0",
        ".Set Cabinet=on", ".Set Compress=on", ".Set CompressionType=LZX", ".Set CompressionMemory=21",
        ".Set InfFileName=nul", ".Set RptFileName=nul", *('"%s" %s' % (path, name) for name, path in files.items()))) + "\n", encoding="mbcs")
    subprocess.run(["makecab", "/F", str(ddf)], check=True, stdout=subprocess.DEVNULL)


def environment():
    """Batch lines that make the x86 build tools available."""
    vs = subprocess.run([str(VSWHERE), "-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                         "-property", "installationPath"], capture_output=True, text=True, check=True).stdout.strip()
    return 'set "PATH=%s;%%PATH%%"\ncall "%s\\VC\\Auxiliary\\Build\\vcvars32.bat" >nul || exit /b 1' % (VSWHERE.parent, vs)


def difference(new, old):
    """XOR of both, as long as `new`."""
    a = np.frombuffer(new, "uint8").copy()
    b = np.frombuffer(old, "uint8")[:len(a)]
    a[:len(b)] ^= b
    return a.tobytes()


def payload(version, original, fixed, files, pictures, game, name):
    """Write NAME.cab and NAME.txt. `files` maps paths in the game folder to local files, `pictures` those
    of redrawn pictures to (archive, local file)."""
    lines = [version, original, fixed]
    parts = []
    for target, path in files.items():
        lines.append("%s %s" % (sha(path.read_bytes()), target.replace("/", "\\")))
        parts.append(path)
    changes = WORK / (name + "-changes")
    changes.mkdir(exist_ok=True)
    archives = {}
    for i, (target, (archive, path)) in enumerate(pictures.items()):
        if archive not in archives:
            archives[archive] = zipfile.ZipFile(game / "Data" / archive)
        new = path.read_bytes()
        lines.append("%s@%s %s" % (sha(new), archive, target.replace("/", "\\")))
        parts.append(changes / str(i))
        parts[-1].write_bytes(difference(new, archives[archive].read(target.removeprefix("Data/"))))
    for archive in archives.values():
        archive.close()
    cabinet({"f%03d" % i: path for i, path in enumerate(parts)}, WORK / (name + ".cab"))
    (WORK / (name + ".txt")).write_bytes("".join(line + "\n" for line in lines).encode("ascii"))


def compile_all():
    flags = "/nologo /std:c++17 /W4 /WX /O2 /MT /EHsc /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601"
    libs = "comctl32.lib gdiplus.lib user32.lib gdi32.lib advapi32.lib ole32.lib shell32.lib setupapi.lib bcrypt.lib"
    script = WORK / "build.cmd"
    script.write_text("\n".join((
        "@echo off", environment(), "rc /nologo installer.rc || exit /b 1",
        "cl %s core.cpp main.cpp installer.res /Fe:installer.exe /link /SUBSYSTEM:WINDOWS,6.01 /MANIFEST:NO %s || exit /b 1" % (flags, libs),
        'cl %s core.cpp "%s" /Fe:package_files_test.exe /link /MANIFEST:EMBED %s || exit /b 1' % (flags, ROOT / "tests/installer_test.cpp", libs),
        'cl %s core.cpp "%s" /Fe:package_whole_test.exe /link /MANIFEST:EMBED %s || exit /b 1' % (flags, ROOT / "tests/package_test.cpp", libs))) + "\n")
    r = subprocess.run(["cmd", "/d", "/c", str(script)], cwd=WORK, capture_output=True, text=True, errors="replace")
    if r.returncode:
        raise SystemExit("build_installer: compilation failed\n" + r.stdout + r.stderr)


def small_test():
    """Run tests/installer_test.cpp with small stand-ins."""
    folder = WORK / "small"
    folder.mkdir(exist_ok=True)
    fixed = b"fixed program " * 5000
    contents = {"dinput.dll": b"plug-in", "ffcn.ini": b"[Screen]", "d3d8.dll": b"d3d8", "Data/Lang/Chinese/strings.dat": b"strings",
                "Data/Art/library/interface_elements/font.tga": b"font" * 1000}
    files = {}
    for i, (name, data) in enumerate(contents.items()):
        files[name] = folder / str(i)
        files[name].write_bytes(data)
    old, new = b"old picture " * 3000, b"new and longer picture " * 3000
    (folder / "Data").mkdir(exist_ok=True)
    with zipfile.ZipFile(folder / "Data/art.ff", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("art/other/sign.tga", b"another picture of the same name")
        z.writestr("Art/library/sign.tga", old)
        z.writestr("stored.txt", b"stored", zipfile.ZIP_STORED)
    (folder / "sign.tga").write_bytes(new)
    payload("2", sha(b"original program"), sha(fixed), files, {"Data/Art/library/sign.tga": ("art.ff", folder / "sign.tga")}, folder, "small")
    with tempfile.TemporaryDirectory() as game:
        subprocess.run([str(WORK / "package_files_test.exe"), game, str(WORK / "small.cab"), str(WORK / "small.txt"), str(folder / "Data/art.ff")], check=True)


def whole_test(game):
    """Install and remove the finished package beside copies of the game's own files."""
    with tempfile.TemporaryDirectory() as folder:
        for name in ("fforce.exe", "Data/Lang/English/speech.dat", "Data/art.ff", "Data/cutscenes.ff"):
            target = Path(folder) / name
            target.parent.mkdir(parents=True, exist_ok=True)
            kept = game / (name + ".original")
            shutil.copyfile(kept if kept.exists() else game / name, target)
        subprocess.run([str(WORK / "package_whole_test.exe"), folder, str(WORK / "payload.cab"), str(WORK / "payload.txt")], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--version", required=True)
    p.add_argument("--fix", type=Path, help="without it the d3d8.dll in the game folder is taken")
    p.add_argument("--game", type=Path, default=catalog.GAME)
    p.add_argument("--gog", type=Path, help="the GOG version, to test the finished package with it too")
    a = p.parse_args()
    inputs = json.loads((ROOT / "inputs.json").read_text(encoding="utf-8"))["files"]
    if a.fix:
        if sha(a.fix.read_bytes()) != inputs["freedom_force_mouse_fix.zip"]["sha256"]:
            raise SystemExit("build_installer: the mouse fix is not the expected file")
        with zipfile.ZipFile(a.fix) as z:
            wrapper = z.read("d3d8.dll")
    else:
        wrapper = (a.game / "d3d8.dll").read_bytes()
    if sha(wrapper) != inputs["d3d8.dll"]["sha256"]:
        raise SystemExit("build_installer: d3d8.dll is not the expected file")
    old = build_font.problems(ROOT / "build/bin/dinput.dll", PACKAGE)
    if old:
        raise SystemExit("build_installer: run build_font.py and then build_plugin.ps1 again: " + "; ".join(old))
    WORK.mkdir(parents=True, exist_ok=True)
    (WORK / "d3d8.dll").write_bytes(wrapper)
    fixed = inputs["GOG fforce.exe"]["sha256"]
    licenses = b"d3d8.dll: d3d8to9, https://github.com/crosire/d3d8to9\r\n\r\n" + (ROOT / "assets/licenses/d3d8to9.txt").read_bytes()
    for name in fonts.LICENSES:
        licenses += b"\r\n\r\nLetters in Data/Art: %s\r\n\r\n" % name.encode() + fonts.license_path(fonts.FONT_DIR, name).read_bytes()
    licenses += b"\r\n\r\nIcons in the installer: Font Awesome Free 6.7.2, https://fontawesome.com, CC BY 4.0\r\n\r\n" + (ROOT / "assets/licenses/fontawesome.txt").read_bytes()
    (WORK / "licenses.txt").write_bytes(licenses)
    files = {"ffcn-licenses.txt": WORK / "licenses.txt", "dinput.dll": ROOT / "build/bin/dinput.dll", "ffcn.ini": ROOT / "assets/ffcn.ini", "d3d8.dll": WORK / "d3d8.dll"}
    for path in sorted(PACKAGE.rglob("*")):
        if path.is_file():
            files[path.relative_to(PACKAGE).as_posix()] = path
    pictures = {}
    for entry in json.loads((catalog.LOCALE / "images.json").read_text(encoding="utf-8"))["pictures"]:
        for texture in sorted(t for row in entry["textures"] + [entry.get("copies", [])] for t in row):
            archive, name = texture.split(":", 1)
            pictures["Data/" + name] = archive + ".ff", PICTURES / archive / name
    twice = {n.lower() for n in files} & {n.lower() for n in pictures}
    if twice:
        raise SystemExit("build_installer: drawn twice: %s" % sorted(twice))
    for f in SOURCE.iterdir():
        shutil.copy2(f, WORK / f.name)
    icon(WORK / "app.ico")
    draw_installer.page(a.version, WORK / "page.png")
    draw_installer.label_font(WORK / "label.ttf")
    draw_installer.icons(WORK / "icons.h")
    shutil.copyfile(fonts.FONT_DIR / "ZCOOLKuaiLe-Regular.ttf", WORK / "text.ttf")
    numbers = (a.version.split(".") + ["0"] * 4)[:4]
    (WORK / "version.h").write_text('#define VERSION_NUMBERS %s\n#define VERSION_TEXT "%s"\n' % (",".join(numbers), a.version))
    payload(a.version, inputs["fforce.exe"]["sha256"], fixed, files, pictures, a.game, "payload")
    compile_all()
    small_test()
    for game in (a.game, a.gog):
        if game:
            whole_test(game)
    target = ROOT / "dist" / ("FreedomForce-zh-CN-v%s.exe" % a.version)
    target.parent.mkdir(exist_ok=True)
    shutil.copy2(WORK / "installer.exe", target)
    print("%s, %d files, %d bytes, sha256 %s" % (target.name, len(files) + len(pictures), target.stat().st_size, sha(target.read_bytes())))


if __name__ == "__main__":
    main()
