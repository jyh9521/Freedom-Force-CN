"""Pack the translation into a single-file installer and test its file operations.

usage: build_installer.py --version TEXT --fix FIX_ZIP [--game GAME_DIR]

Needs build/package from build_font.py, build_text.py and build_images.py, build/bin/dinput.dll from
build_plugin.ps1 and the MSVC x86 build tools. FIX_ZIP is freedom_force_mouse_fix.zip; only its open source
d3d8.dll goes into the installer. With --game the finished package is also installed into a temporary
folder that holds copies of the few files the installer looks at.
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

from PIL import Image, ImageDraw

import fonts

ROOT = Path(__file__).resolve().parent.parent
SOURCE = ROOT / "src/installer"
WORK = ROOT / "build/installer"
PACKAGE = ROOT / "build/package"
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


def payload(version, original, fixed, files, name):
    """Write NAME.cab and NAME.txt. `files` maps paths in the game folder to local files."""
    cabinet({"f%03d" % i: path for i, path in enumerate(files.values())}, WORK / (name + ".cab"))
    lines = [version, original, fixed] + ["%s %s" % (sha(path.read_bytes()), target.replace("/", "\\")) for target, path in files.items()]
    (WORK / (name + ".txt")).write_bytes("".join(line + "\n" for line in lines).encode("ascii"))


def compile_all():
    flags = "/nologo /std:c++17 /W4 /WX /O2 /MT /EHsc /utf-8 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0601"
    libs = "user32.lib gdi32.lib advapi32.lib ole32.lib shell32.lib setupapi.lib bcrypt.lib winhttp.lib"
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
    payload("2", sha(b"original program"), sha(fixed), files, "small")
    with zipfile.ZipFile(folder / "fix.zip", "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("fforce.exe", fixed)
        z.writestr("stored.txt", b"stored", zipfile.ZIP_STORED)
    with tempfile.TemporaryDirectory() as game:
        subprocess.run([str(WORK / "package_files_test.exe"), game, str(WORK / "small.cab"), str(WORK / "small.txt"), str(folder / "fix.zip")], check=True)


def whole_test(game, fix):
    """Install and remove the finished package beside copies of the game's own files."""
    with tempfile.TemporaryDirectory() as folder:
        for name in ("fforce.exe", "Data/Lang/English/speech.dat", "Data/art.ff"):
            target = Path(folder) / name
            target.parent.mkdir(parents=True, exist_ok=True)
            if name.endswith(".ff"):
                target.write_bytes(b"-")
            else:
                shutil.copyfile(game / (name + ".original") if (game / (name + ".original")).exists() else game / name, target)
        subprocess.run([str(WORK / "package_whole_test.exe"), folder, str(WORK / "payload.cab"), str(WORK / "payload.txt"), str(fix)], check=True)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--version", required=True)
    p.add_argument("--fix", type=Path, required=True)
    p.add_argument("--game", type=Path)
    a = p.parse_args()
    inputs = json.loads((ROOT / "inputs.json").read_text(encoding="utf-8"))["files"]
    if sha(a.fix.read_bytes()) != inputs["freedom_force_mouse_fix.zip"]["sha256"]:
        raise SystemExit("build_installer: the mouse fix is not the expected file")
    WORK.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(a.fix) as z:
        (WORK / "d3d8.dll").write_bytes(z.read("d3d8.dll"))
        fixed = sha(z.read("fforce.exe"))
    licenses = b"d3d8.dll: d3d8to9, https://github.com/crosire/d3d8to9\r\n\r\n" + (ROOT / "assets/licenses/d3d8to9.txt").read_bytes()
    for name in fonts.LICENSES:
        licenses += b"\r\n\r\nLetters in Data/Art: %s\r\n\r\n" % name.encode() + fonts.license_path(fonts.FONT_DIR, name).read_bytes()
    (WORK / "licenses.txt").write_bytes(licenses)
    files = {"ffcn-licenses.txt": WORK / "licenses.txt", "dinput.dll": ROOT / "build/bin/dinput.dll", "ffcn.ini": ROOT / "assets/ffcn.ini", "d3d8.dll": WORK / "d3d8.dll"}
    for path in sorted(PACKAGE.rglob("*")):
        if path.is_file():
            files[path.relative_to(PACKAGE).as_posix()] = path
    for f in SOURCE.iterdir():
        shutil.copy2(f, WORK / f.name)
    icon(WORK / "app.ico")
    payload(a.version, inputs["fforce.exe"]["sha256"], fixed, files, "payload")
    compile_all()
    small_test()
    if a.game:
        whole_test(a.game, a.fix)
    target = ROOT / "dist" / ("FreedomForce-zh-CN-%s.exe" % a.version)
    target.parent.mkdir(exist_ok=True)
    shutil.copy2(WORK / "installer.exe", target)
    print("%s, %d files, %d bytes, sha256 %s" % (target.name, len(files), target.stat().st_size, sha(target.read_bytes())))


if __name__ == "__main__":
    main()
