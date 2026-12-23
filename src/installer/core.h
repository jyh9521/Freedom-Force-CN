// Installing, updating and removing the translation. No window code here, so tests can drive it.
#pragma once
#include <string>
#include <vector>

struct PayloadFile { std::string sha256; std::wstring path; };  // path below the game folder

struct Payload {
    std::string version;
    std::string originalExe, fixedExe;  // SHA-256 of fforce.exe from Steam and from the mouse fix
    std::vector<PayloadFile> files;     // named f000, f001, ... in the cabinet
    std::vector<unsigned char> cab;
};

Payload readPayload(const std::string& info, std::vector<unsigned char> cab);  // info: payload.txt

enum class State {
    NoGame,        // the folder is not Freedom Force
    WrongExe,      // fforce.exe is neither of the two known versions
    Ready,         // nothing installed yet
    Installed,     // this version is installed
    Incomplete,    // this version, but a file is missing, for example after a file check in Steam
    OtherVersion,  // another version that this installer wrote
    Foreign,       // a file with one of our names that the installer did not write, or that was changed later
};

enum class Exe { Original, Fixed, Other };

struct Result { bool ok; std::wstring text; };

std::string sha256(const void* data, size_t size);
std::string sha256File(const std::wstring& path);  // empty when unreadable
Exe exeOf(const std::wstring& game, const Payload& payload);
State inspect(const std::wstring& game, const Payload& payload, std::wstring* file = nullptr);
std::wstring describe(State state, const std::wstring& file);

// `exe` is fforce.exe from the mouse fix, or empty to leave the game's own.
Result install(const std::wstring& game, const Payload& payload, const std::vector<unsigned char>& exe);
Result uninstall(const std::wstring& game, const Payload& payload);
std::wstring findGame();

// Unpack one file of a ZIP archive. Empty when it is missing or damaged.
std::vector<unsigned char> unzip(const std::vector<unsigned char>& zip, const char* name);
std::vector<unsigned char> readFile(const std::wstring& path);
