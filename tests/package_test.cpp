// Installs and removes the finished package in a disposable folder.
// usage: package_test FOLDER PAYLOAD_CAB PAYLOAD_TXT FIX_ZIP
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "../src/installer/core.h"

int wmain(int argc, wchar_t** argv) {
    if (argc != 5) return 2;
    const std::wstring game = argv[1];
    const auto info = readFile(argv[3]);
    const Payload p = readPayload(std::string(info.begin(), info.end()), readFile(argv[2]));
    const auto exe = unzip(readFile(argv[4]), "fforce.exe");
    const std::string before = sha256File(game + L"\\fforce.exe");
    const bool ready = inspect(game, p) == State::Ready && exeOf(game, p) == Exe::Original && !exe.empty();
    const Result in = install(game, p, exe);
    const bool installed = in.ok && inspect(game, p) == State::Installed && exeOf(game, p) == Exe::Fixed;
    const Result out = uninstall(game, p);
    const bool removed = out.ok && inspect(game, p) == State::Ready && sha256File(game + L"\\fforce.exe") == before &&
        GetFileAttributesW((game + L"\\Data\\Lang\\Chinese").c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((game + L"\\dinput.dll").c_str()) == INVALID_FILE_ATTRIBUTES;
    printf("whole package: ready %d, installed %d, removed %d\n", ready, installed, removed);
    return ready && installed && removed ? 0 : 1;
}
