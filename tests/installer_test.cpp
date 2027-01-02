// Drives the installer's file operations on a disposable folder with small stand-ins for the files.
// usage: installer_test FOLDER PAYLOAD_CAB PAYLOAD_TXT ART_FF
// The files in the cabinet, the original program ("original program") and the archive come from tools/build_installer.py.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include "../src/installer/core.h"

static int g_failures, g_checks;
#define CHECK(x) do { ++g_checks; if (!(x)) { ++g_failures; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static void write(const std::wstring& p, const std::string& s) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"wb") || !f) { printf("cannot write\n"); exit(2); }
    fwrite(s.data(), 1, s.size(), f);
    fclose(f);
}
static std::string text(const std::wstring& p) { const auto d = readFile(p); return std::string(d.begin(), d.end()); }
static bool there(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Names and contents of everything below a folder.
static std::string snapshot(const std::wstring& folder) {
    std::string all;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((folder + L"\\*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return all;
    do {
        const std::wstring name = d.cFileName;
        if (name == L"." || name == L"..") continue;
        for (wchar_t c : name) all += static_cast<char>(c);
        all += d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY ? "{" + snapshot(folder + L"\\" + name) + "}" : "=" + text(folder + L"\\" + name) + ";";
    } while (FindNextFileW(h, &d));
    FindClose(h);
    return all;
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 5) return 2;
    const std::wstring game = argv[1], root = game + L"\\", exe = root + L"fforce.exe", chinese = root + L"Data\\Lang\\Chinese\\",
                       record = root + L"FreedomForce_zh-CN.install";
    const std::string info = text(argv[3]);
    const Payload p = readPayload(info, readFile(argv[2]));
    CHECK(p.files.size() == 6 && p.version == "2");
    const auto zip = readFile(argv[4]);
    const std::string art(zip.begin(), zip.end());
    CHECK(unzip(zip, "Art/library/sign.tga").size() == 36000 && unzip(zip, "stored.txt").size() == 6 && unzip(zip, "sign.tga").empty());
    for (size_t i = 0; i < zip.size(); i += 7) {  // damaged archives must not do harm
        auto bad = zip;
        bad[i] ^= 0x41;
        const auto r = unzip(bad, "Art/library/sign.tga");
        if (!r.empty()) (void)sha256(r.data(), r.size());
        bad.resize(i);
        unzip(bad, "Art/library/sign.tga");
    }

    CHECK(inspect(game, p) == State::NoGame && !install(game, p).ok);
    for (const wchar_t* d : {L"Data", L"Data\\Lang", L"Data\\Lang\\English"}) CreateDirectoryW((root + d).c_str(), nullptr);
    write(exe, "unknown program");
    write(root + L"Data\\art.ff", art);
    write(root + L"Data\\Lang\\English\\speech.dat", "speech list");
    CHECK(inspect(game, p) == State::WrongExe && !install(game, p).ok && !there(chinese));
    write(exe, "original program");
    CHECK(inspect(game, p) == State::Ready && exeOf(game, p) == Exe::Original);
    const std::string clean = snapshot(game);

    // A damaged package or program changes nothing.
    Payload bad = p;
    bad.cab[bad.cab.size() / 2] ^= 0x55;
    CHECK(!install(game, bad).ok && snapshot(game) == clean);
    // So does another version of the game's pictures.
    std::string other = art;
    other[art.find("Art/library/sign.tga") + 30] ^= 1;
    for (const std::string& data : {other, std::string("no archive")}) {
        write(root + L"Data\\art.ff", data);
        CHECK(!install(game, p).ok);
        write(root + L"Data\\art.ff", art);
        CHECK(snapshot(game) == clean);
    }

    // Install, repeat, remove.
    CHECK(install(game, p).ok && inspect(game, p) == State::Installed && exeOf(game, p) == Exe::Original);
    CHECK(text(chinese + L"speech.dat") == "speech list" && text(root + L"Data\\Art\\library\\sign.tga").substr(0, 23) == "new and longer picture ");
    const std::string full = snapshot(game);
    CHECK(full.find(".ffcn-") == std::string::npos);
    CHECK(install(game, p).ok && snapshot(game) == full);
    CHECK(uninstall(game, p).ok && snapshot(game) == clean);
    CHECK(uninstall(game, p).ok && snapshot(game) == clean);

    // A lost file is repaired.
    CHECK(install(game, p).ok);
    for (const wchar_t* name : {L"Data\\Lang\\Chinese\\strings.dat", L"Data\\Art\\library\\sign.tga"}) {
        DeleteFileW((root + name).c_str());
        CHECK(inspect(game, p) == State::Incomplete && install(game, p).ok && snapshot(game) == full);
    }
    CHECK(uninstall(game, p).ok && snapshot(game) == clean);

    // The player's settings survive a repair and an update.
    CHECK(install(game, p).ok);
    write(root + L"ffcn.ini", "my settings");
    CHECK(inspect(game, p) == State::Installed && install(game, p).ok && text(root + L"ffcn.ini") == "my settings");

    // Update from another version, with one file that no longer exists in this one.
    std::string old = text(record);
    old = "1" + old.substr(1);
    write(root + L"Data\\gone.txt", "gone");
    write(chinese + L"strings.dat", "older strings");
    old += sha256("gone", 4) + " + Data\\gone.txt\n" + sha256("older strings", 13) + " + Data\\Lang\\Chinese\\strings.dat\n";
    write(record, old);
    CHECK(inspect(game, p) == State::OtherVersion);
    write(root + L"ffcn.ini", "older settings");
    write(record, old + sha256("older settings", 14) + " + ffcn.ini\n");
    const std::string older = snapshot(game);
    HANDLE busy = CreateFileW((chinese + L"strings.dat").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!install(game, p).ok && snapshot(game) == older);
    CloseHandle(busy);
    CHECK(install(game, p).ok && inspect(game, p) == State::Installed && !there(root + L"Data\\gone.txt"));
    CHECK(text(root + L"ffcn.ini") == "[Screen]");
    CHECK(uninstall(game, p).ok && snapshot(game) == clean);

    // Files of someone else are neither replaced nor removed.
    write(root + L"dinput.dll", "another wrapper");
    std::wstring name;
    CHECK(inspect(game, p, &name) == State::Foreign && name == L"dinput.dll" && !install(game, p).ok && text(root + L"dinput.dll") == "another wrapper");
    DeleteFileW((root + L"dinput.dll").c_str());
    CHECK(install(game, p).ok);
    write(chinese + L"strings.dat", "edited by someone");
    CHECK(inspect(game, p) == State::Foreign && !install(game, p).ok);
    CHECK(uninstall(game, p).ok && text(chinese + L"strings.dat") == "edited by someone" && exeOf(game, p) == Exe::Original);
    DeleteFileW((chinese + L"strings.dat").c_str());
    RemoveDirectoryW((root + L"Data\\Lang\\Chinese").c_str());
    CHECK(snapshot(game) == clean);

    // Versions up to 0.1.1 replaced the program: it stays when updating, and the old one returns with the removal.
    std::string fixed;
    for (int i = 0; i < 5000; ++i) fixed += "fixed program ";
    CHECK(sha256(fixed.data(), fixed.size()) == p.fixedExe);
    CHECK(install(game, p).ok);
    write(record, "1" + text(record).substr(1) + p.fixedExe + " + fforce.exe\n");
    write(root + L"fforce.exe.original", "original program");
    write(exe, fixed);
    CHECK(inspect(game, p) == State::OtherVersion && install(game, p).ok && inspect(game, p) == State::Installed && exeOf(game, p) == Exe::Fixed);
    CHECK(install(game, p).ok && text(root + L"fforce.exe.original") == "original program");
    CHECK(uninstall(game, p).ok && snapshot(game) == clean);
    // The same after Steam put its program back.
    CHECK(install(game, p).ok);
    write(record, "1" + text(record).substr(1) + p.fixedExe + " + fforce.exe\n");
    write(root + L"fforce.exe.original", "original program");
    CHECK(install(game, p).ok && inspect(game, p) == State::Installed && uninstall(game, p).ok && snapshot(game) == clean);

    // The program from GOG is the one of the mouse fix. It is never touched.
    write(exe, fixed);
    const std::string gog = snapshot(game);
    CHECK(inspect(game, p) == State::Ready && install(game, p).ok && inspect(game, p) == State::Installed && exeOf(game, p) == Exe::Fixed);
    CHECK(!there(root + L"fforce.exe.original") && install(game, p).ok && uninstall(game, p).ok && snapshot(game) == gog);

    // The player installed the mouse fix by hand: it stays after the removal.
    write(root + L"d3d8.dll", "d3d8");
    write(exe, fixed);
    const std::string manual = snapshot(game);
    CHECK(inspect(game, p) == State::Ready && install(game, p).ok && inspect(game, p) == State::Installed && !there(root + L"fforce.exe.original"));
    CHECK(install(game, p).ok && uninstall(game, p).ok && snapshot(game) == manual);

    printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
