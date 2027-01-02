#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <setupapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include "core.h"

using std::string;
using std::vector;
using std::wstring;

namespace {

const wchar_t kExe[] = L"fforce.exe";
const wchar_t kExeKept[] = L"fforce.exe.original";  // versions up to 0.1.1 replaced the program
// Version, then one line for each file: SHA-256, "+" (written by the installer) or "=" (was there before), path.
const wchar_t kRecord[] = L"FreedomForce_zh-CN.install";
const wchar_t kSettings[] = L"ffcn.ini";  // may be edited by the player
// The settings as versions up to 0.1.1 wrote them.
const char kFirstSettings[] = "f2847ec077ea4b2ca6d2c6c84d8acb2a93ee56879e4feb89e59d10530043dc81";
// The recordings stay English, so their list is a copy of the English one.
const wchar_t kSpeechFrom[] = L"Data\\Lang\\English\\speech.dat";
const wchar_t kSpeech[] = L"Data\\Lang\\Chinese\\speech.dat";
const wchar_t kNew[] = L".ffcn-new", kOld[] = L".ffcn-old";

struct Entry { string sha256; char kind; wstring path; };
struct Record { string version; vector<Entry> entries; };

bool exists(const wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

bool same(const wstring& a, const wchar_t* b) { return !_wcsicmp(a.c_str(), b); }

wstring reason(const wstring& what) {
    DWORD e = GetLastError();
    wchar_t* text = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0,
                   reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    wstring r = what + L"（错误 " + std::to_wstring(e) + L"）\n" + (text ? text : L"");
    LocalFree(text);
    return r;
}

bool writeAll(const wstring& path, const void* data, size_t size) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    bool ok = WriteFile(f, data, static_cast<DWORD>(size), &done, nullptr) && done == size && FlushFileBuffers(f);
    DWORD e = GetLastError();
    CloseHandle(f);
    if (!ok) { DeleteFileW(path.c_str()); SetLastError(e); }
    return ok;
}

bool gameRunning() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W p{sizeof p};
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &p); ok && !found; ok = Process32NextW(s, &p)) found = !_wcsicmp(p.szExeFile, kExe);
    CloseHandle(s);
    return found;
}

bool move(const wstring& from, const wstring& to) {
    return MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
}

void makeFolders(const wstring& game, const wstring& path) {
    for (size_t at = 0; (at = path.find(L'\\', at)) != wstring::npos; ++at) CreateDirectoryW((game + L"\\" + path.substr(0, at)).c_str(), nullptr);
}

// Removes the folders above a deleted file that are empty now.
void dropFolders(const wstring& game, wstring path) {
    for (size_t at; (at = path.rfind(L'\\')) != wstring::npos;) {
        path.resize(at);
        if (!RemoveDirectoryW((game + L"\\" + path).c_str())) return;
    }
}

bool safePath(const wstring& p) {
    return !p.empty() && p[0] != L'\\' && p.find(L':') == wstring::npos && p.find(L"..") == wstring::npos && p.find(L'/') == wstring::npos;
}

vector<string> split(const string& text) {
    vector<string> lines;
    for (size_t at = 0, end; (end = text.find('\n', at)) != string::npos; at = end + 1) lines.push_back(text.substr(at, end - at));
    return lines;
}

Record readRecord(const wstring& game) {
    const auto data = readFile(game + L"\\" + kRecord);
    Record r;
    const auto lines = split(string(data.begin(), data.end()));
    if (lines.empty()) return r;
    r.version = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) {
        const string& l = lines[i];
        if (l.size() < 68 || l[64] != ' ' || l[66] != ' ') continue;
        const wstring path(l.begin() + 67, l.end());
        if (safePath(path)) r.entries.push_back({l.substr(0, 64), l[65], path});
    }
    return r;
}

bool writeRecord(const wstring& game, const string& version, const vector<Entry>& entries) {
    string text = version + "\n";
    for (const Entry& e : entries) {
        text += e.sha256 + " " + e.kind + " ";
        for (wchar_t c : e.path) text += static_cast<char>(c);  // all paths are ASCII
        text += "\n";
    }
    const wstring path = game + L"\\" + kRecord;
    return writeAll(path + kNew, text.data(), text.size()) && move(path + kNew, path);
}

bool recorded(const Record& r, const wstring& path, const string& sha, char kind = 0) {
    for (const Entry& e : r.entries)
        if (!_wcsicmp(e.path.c_str(), path.c_str()) && e.sha256 == sha && (!kind || e.kind == kind)) return true;
    return false;
}

UINT CALLBACK extractOne(PVOID context, UINT message, UINT_PTR p1, UINT_PTR) {
    if (message == SPFILENOTIFY_FILEINCABINET) {
        auto info = reinterpret_cast<FILE_IN_CABINET_INFO_W*>(p1);
        const auto& targets = *static_cast<const vector<wstring>*>(context);
        const size_t i = info->NameInCabinet[0] == L'f' ? wcstoul(info->NameInCabinet + 1, nullptr, 10) : targets.size();
        if (i >= targets.size() || targets[i].size() >= MAX_PATH) return FILEOP_SKIP;
        wcscpy_s(info->FullTargetName, targets[i].c_str());
        return FILEOP_DOIT;
    }
    if (message == SPFILENOTIFY_FILEEXTRACTED) return reinterpret_cast<FILEPATHS_W*>(p1)->Win32Error;
    return NO_ERROR;
}

wstring registry(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t b[MAX_PATH * 2];
    DWORD size = sizeof b;
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, b, &size)) return {};
    return b;
}

// Turns the unpacked differences into pictures with the help of the game's own archives.
wstring redraw(const wstring& root, const Payload& payload) {
    wstring open;
    vector<unsigned char> archive;
    for (const PayloadFile& f : payload.files) {
        if (f.archive.empty()) continue;
        if (f.archive != open) {
            open = f.archive;
            vector<unsigned char>().swap(archive);
            archive = readFile(root + L"Data\\" + open);
            if (archive.empty()) return reason(L"无法读取 Data\\" + open);
        }
        string name;  // the path without "Data"; all paths are ASCII
        for (wchar_t c : f.path.substr(5)) name += c == L'\\' ? '/' : static_cast<char>(c);
        const auto old = unzip(archive, name.c_str());
        auto picture = readFile(root + f.path + kNew);
        for (size_t i = 0; i < picture.size() && i < old.size(); ++i) picture[i] ^= old[i];
        if (old.empty() || sha256(picture.data(), picture.size()) != f.sha256)
            return L"Data\\" + open + L" 不是已知的版本，请先在 Steam 或 GOG Galaxy 里验证游戏文件";
        if (!writeAll(root + f.path + kNew, picture.data(), picture.size())) return reason(L"无法写入 " + f.path);
    }
    return {};
}

// Decoder for the "deflate" method (RFC 1951).
struct Inflate {
    const unsigned char* in;
    size_t size, at = 0;
    unsigned bits = 0, count = 0;
    vector<unsigned char>& out;
    size_t limit;
    bool bad = false;

    struct Tree { unsigned short count[16], symbol[288]; };

    unsigned take(unsigned n) {
        while (count < n) {
            if (at >= size) { bad = true; return 0; }
            bits |= static_cast<unsigned>(in[at++]) << count;
            count += 8;
        }
        const unsigned v = bits & ((1u << n) - 1);
        bits >>= n;
        count -= n;
        return v;
    }
    static void build(Tree& t, const unsigned char* lengths, int n) {
        memset(t.count, 0, sizeof t.count);
        for (int i = 0; i < n; ++i) ++t.count[lengths[i]];
        t.count[0] = 0;
        unsigned short start[16] = {};
        for (int i = 1; i < 16; ++i) start[i] = static_cast<unsigned short>(start[i - 1] + t.count[i - 1]);
        for (int i = 0; i < n; ++i)
            if (lengths[i]) t.symbol[start[lengths[i]]++] = static_cast<unsigned short>(i);
    }
    int decode(const Tree& t) {
        int code = 0, first = 0, index = 0;
        for (int length = 1; length < 16 && !bad; ++length) {
            code |= static_cast<int>(take(1));
            const int n = t.count[length];
            if (code - n < first) return t.symbol[index + code - first];
            index += n;
            first = (first + n) << 1;
            code <<= 1;
        }
        bad = true;
        return 0;
    }
    void codes(const Tree& literals, const Tree& distances) {
        static const unsigned short base[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const unsigned char extra[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const unsigned short far_[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        while (!bad) {
            int s = decode(literals);
            if (bad || s == 256) return;
            if (s < 256) {
                if (out.size() >= limit) { bad = true; return; }
                out.push_back(static_cast<unsigned char>(s));
                continue;
            }
            s -= 257;
            if (s >= 29) { bad = true; return; }
            const size_t length = base[s] + take(extra[s]);
            const int d = decode(distances);
            if (bad || d >= 30) { bad = true; return; }
            const size_t back = far_[d] + take(d < 4 ? 0 : d / 2 - 1);
            if (bad || back > out.size() || out.size() + length > limit) { bad = true; return; }
            for (size_t i = 0; i < length; ++i) out.push_back(out[out.size() - back]);
        }
    }
    bool run() {
        for (bool last = false; !last && !bad;) {
            last = take(1) != 0;
            const unsigned type = take(2);
            unsigned char lengths[320] = {};
            Tree literals, distances;
            if (type == 0) {
                bits = count = 0;
                if (at + 4 > size) return false;
                const size_t n = in[at] | in[at + 1] << 8;
                at += 4;
                if (at + n > size || out.size() + n > limit) return false;
                out.insert(out.end(), in + at, in + at + n);
                at += n;
                continue;
            }
            if (type == 1) {
                for (int i = 0; i < 288; ++i) lengths[i] = static_cast<unsigned char>(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
                build(literals, lengths, 288);
                for (int i = 0; i < 30; ++i) lengths[i] = 5;
                build(distances, lengths, 30);
            } else if (type == 2) {
                static const unsigned char order[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                const int nl = static_cast<int>(take(5)) + 257, nd = static_cast<int>(take(5)) + 1, nc = static_cast<int>(take(4)) + 4;
                if (nl > 286 || nd > 30) return false;
                for (int i = 0; i < nc; ++i) lengths[order[i]] = static_cast<unsigned char>(take(3));
                build(literals, lengths, 19);
                memset(lengths, 0, sizeof lengths);
                for (int i = 0; i < nl + nd && !bad;) {
                    const int s = decode(literals);
                    if (s < 16) { lengths[i++] = static_cast<unsigned char>(s); continue; }
                    if (s == 16 && !i) return false;
                    const unsigned char v = s == 16 ? lengths[i - 1] : 0;
                    int n = s == 16 ? 3 + take(2) : s == 17 ? 3 + take(3) : 11 + take(7);
                    if (i + n > nl + nd) return false;
                    while (n--) lengths[i++] = v;
                }
                Tree both;
                build(both, lengths, nl);
                build(distances, lengths + nl, nd);
                literals = both;
            } else {
                return false;
            }
            codes(literals, distances);
        }
        return !bad;
    }
};

}  // namespace

vector<unsigned char> readFile(const wstring& path) {
    vector<unsigned char> d;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return d;
    d.resize(GetFileSize(f, nullptr));
    DWORD n = 0;
    if (!ReadFile(f, d.data(), static_cast<DWORD>(d.size()), &n, nullptr) || n != d.size()) d.clear();
    CloseHandle(f);
    return d;
}

string sha256(const void* data, size_t size) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    string out;
    unsigned char d[32];
    if (!BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) && !BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) &&
        !BCryptHashData(hash, static_cast<unsigned char*>(const_cast<void*>(data)), static_cast<ULONG>(size), 0) && !BCryptFinishHash(hash, d, 32, 0))
        for (unsigned char c : d) { out += "0123456789abcdef"[c >> 4]; out += "0123456789abcdef"[c & 15]; }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return out;
}

string sha256File(const wstring& path) {
    const auto d = readFile(path);
    return d.empty() ? string() : sha256(d.data(), d.size());
}

Payload readPayload(const string& info, vector<unsigned char> cab) {
    Payload p;
    const auto lines = split(info);
    if (lines.size() < 4) return p;
    p.version = lines[0];
    p.originalExe = lines[1];
    p.fixedExe = lines[2];
    for (size_t i = 3; i < lines.size(); ++i) {  // "SHA-256 path", or "SHA-256@archive path" for a difference
        const string& l = lines[i];
        const size_t space = l.find(' ');
        if (space < 64 || space == string::npos) return {};
        p.files.push_back({l.substr(0, 64), wstring(l.begin() + space + 1, l.end()), space > 64 ? wstring(l.begin() + 65, l.begin() + space) : wstring()});
    }
    p.cab = std::move(cab);
    return p;
}

Exe exeOf(const wstring& game, const Payload& payload) {
    const string now = sha256File(game + L"\\" + kExe);
    return now == payload.originalExe ? Exe::Original : now == payload.fixedExe ? Exe::Fixed : Exe::Other;
}

State inspect(const wstring& game, const Payload& payload, wstring* file) {
    const wstring root = game + L"\\";
    if (game.empty() || !exists(root + kExe) || !exists(root + L"Data\\art.ff") || !exists(root + kSpeechFrom)) return State::NoGame;
    const Record record = readRecord(game);
    bool whole = true;
    const auto check = [&](const wstring& path, const string& wanted) {
        if (!exists(root + path)) { whole = false; return true; }
        if (path == kSettings && !record.version.empty()) return true;
        const string now = sha256File(root + path);
        if (now == wanted) return true;
        whole = false;
        if (recorded(record, path, now)) return true;
        if (file) *file = path;
        return false;
    };
    for (const PayloadFile& f : payload.files)
        if (!check(f.path, f.sha256)) return State::Foreign;
    if (!check(kSpeech, sha256File(root + kSpeechFrom))) return State::Foreign;
    if (exeOf(game, payload) == Exe::Other) return State::WrongExe;
    if (record.version.empty()) return State::Ready;
    if (record.version != payload.version) return State::OtherVersion;
    return whole ? State::Installed : State::Incomplete;
}

wstring describe(State state, const wstring& file) {
    switch (state) {
    case State::NoGame: return L"这个目录里没有《自由力量》，请选择游戏安装目录";
    case State::WrongExe: return L"fforce.exe 不是已知的版本，请先在 Steam 或 GOG Galaxy 里验证游戏文件";
    case State::Ready: return L"可以安装";
    case State::Installed: return L"已安装这个版本";
    case State::Incomplete: return L"有文件缺失或被还原，点“修复”补上";
    case State::OtherVersion: return L"已安装其他版本，点“更新”换成这个版本";
    case State::Foreign: return L"游戏目录里已有别的 " + file + L"，请先把它移走";
    }
    return {};
}

Result install(const wstring& game, const Payload& payload) {
    wstring file;
    const State state = inspect(game, payload, &file);
    if (state == State::NoGame || state == State::WrongExe || state == State::Foreign) return {false, describe(state, file)};
    if (gameRunning()) return {false, L"请先退出游戏"};
    const wstring root = game + L"\\";
    const Record before = readRecord(game);

    // What the folder should hold afterwards.
    vector<Entry> after;
    for (const PayloadFile& f : payload.files) after.push_back({f.sha256, '+', f.path});
    after.push_back({sha256File(root + kSpeechFrom), '+', kSpeech});
    // The program that an earlier version replaced stays, and so does the note to put the old one back.
    const bool replaced = recorded(before, kExe, payload.fixedExe, '+');
    for (Entry& e : after)
        if (sha256File(root + e.path) == e.sha256 && !recorded(before, e.path, e.sha256, '+')) e.kind = '=';

    // Write everything beside its place and check it.
    vector<wstring> staged;
    for (const PayloadFile& f : payload.files) {
        makeFolders(game, f.path);
        staged.push_back(root + f.path + kNew);
    }
    const wstring speech = root + kSpeech + kNew;
    makeFolders(game, kSpeech);
    wstring error;
    wchar_t temp[MAX_PATH], cab[MAX_PATH] = L"";
    if (!GetTempPathW(MAX_PATH, temp) || !GetTempFileNameW(temp, L"ffz", 0, cab)) error = reason(L"无法创建临时文件");
    else if (!writeAll(cab, payload.cab.data(), payload.cab.size())) error = reason(L"无法写入临时文件");
    else if (!SetupIterateCabinetW(cab, 0, extractOne, &staged)) error = reason(L"无法写入游戏目录");
    else if (!CopyFileW((root + kSpeechFrom).c_str(), speech.c_str(), FALSE)) error = reason(L"无法复制语音列表");
    SetFileAttributesW(speech.c_str(), FILE_ATTRIBUTE_NORMAL);
    if (cab[0]) DeleteFileW(cab);
    if (error.empty()) error = redraw(root, payload);
    if (error.empty())
        for (const Entry& e : after)
            if (sha256File(root + e.path + kNew) != e.sha256) { error = L"解出的 " + e.path + L" 校验失败，安装程序可能已损坏"; break; }

    // Until everything is in place the record names the old and the new files, so an interrupted
    // installation can be repaired or removed.
    vector<Entry> both = after;
    both.insert(both.end(), before.entries.begin(), before.entries.end());
    if (error.empty() && !writeRecord(game, payload.version, both)) error = reason(L"无法写入安装记录");

    struct Change { wstring path; bool had; };
    vector<Change> done;
    const auto undo = [&] {
        for (auto c = done.rbegin(); c != done.rend(); ++c) {
            if (c->had) move(c->path + kOld, c->path);
            else DeleteFileW(c->path.c_str());
        }
        done.clear();
    };
    if (error.empty())
        for (const Entry& e : after) {
            const wstring path = root + e.path;
            const bool had = exists(path);
            const string now = had ? sha256File(path) : string();
            if (now == e.sha256) continue;
            // Settings that the player changed stay, others may get new entries.
            if (had && e.path == kSettings && now != kFirstSettings && !recorded(before, e.path, now)) continue;
            if (had && !move(path, path + kOld)) { error = reason(L"无法替换 " + e.path); break; }
            if (!move(path + kNew, path)) {
                error = reason(L"无法写入 " + e.path);
                if (had) move(path + kOld, path);
                break;
            }
            done.push_back({path, had});
        }
    if (error.empty())
        for (const Entry& e : after)
            if (e.path != kSettings && sha256File(root + e.path) != e.sha256) { error = e.path + L" 写入后校验失败"; break; }
    vector<Entry> kept = after;
    if (replaced) kept.push_back({payload.fixedExe, '+', kExe});
    if (error.empty() && !writeRecord(game, payload.version, kept)) error = reason(L"无法写入安装记录");

    if (!error.empty()) {
        undo();
        if (before.version.empty()) DeleteFileW((root + kRecord).c_str());
        else writeRecord(game, before.version, before.entries);
    }
    for (const Change& c : done) DeleteFileW((c.path + kOld).c_str());
    for (const Entry& e : after) DeleteFileW((root + e.path + kNew).c_str());
    if (!error.empty()) {
        for (const Entry& e : after) dropFolders(game, e.path);
        return {false, error};
    }
    // Files of the previous version that are not part of this one.
    for (const Entry& e : before.entries) {
        const bool stays = std::any_of(after.begin(), after.end(), [&](const Entry& a) { return !_wcsicmp(a.path.c_str(), e.path.c_str()); });
        if (stays || e.kind != '+' || same(e.path, kExe) || sha256File(root + e.path) != e.sha256) continue;
        DeleteFileW((root + e.path).c_str());
        dropFolders(game, e.path);
    }
    return {true, L"汉化已安装，可以启动游戏了"};
}

Result uninstall(const wstring& game, const Payload& payload) {
    const Record record = readRecord(game);
    if (record.version.empty()) return {true, L"没有安装汉化"};
    if (gameRunning()) return {false, L"请先退出游戏"};
    const wstring root = game + L"\\";
    const string now = sha256File(root + kExe);
    wstring notes;
    // The program first, if an earlier version replaced it.
    const wstring kept = root + kExeKept;
    if (recorded(record, kExe, now, '+')) {
        if (sha256File(kept) != payload.originalExe) notes += L"\n没有找到原版 fforce.exe 的备份，可以在 Steam 里验证文件来还原";
        else if (!move(kept, root + kExe)) return {false, reason(L"无法还原 fforce.exe")};
    } else if (now == payload.originalExe && sha256File(kept) == payload.originalExe) {
        DeleteFileW(kept.c_str());
    }
    vector<Entry> left;
    for (const Entry& e : record.entries) {
        if (e.kind != '+' || same(e.path, kExe)) continue;
        const wstring path = root + e.path;
        if (!exists(path)) { dropFolders(game, e.path); continue; }
        if (!same(e.path, kSettings) && !recorded(record, e.path, sha256File(path))) {
            notes += L"\n" + e.path + L" 在安装后被改过，没有删除";
            continue;
        }
        if (!DeleteFileW(path.c_str())) {
            if (left.empty()) notes += L"\n" + reason(L"无法删除 " + e.path);
            left.push_back(e);
        }
        dropFolders(game, e.path);
    }
    if (!left.empty()) {
        writeRecord(game, record.version, left);
        return {false, L"没有全部删除，请稍后再试" + notes};
    }
    DeleteFileW((root + kRecord).c_str());
    return {true, L"汉化已卸载" + notes};
}

wstring findGame() {
    vector<wstring> places;
    wstring steam = registry(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steam.empty()) steam = registry(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath");
    for (wchar_t& c : steam) if (c == L'/') c = L'\\';
    if (!steam.empty()) {
        places.push_back(steam);
        const auto data = readFile(steam + L"\\steamapps\\libraryfolders.vdf");
        const string text(data.begin(), data.end());
        for (size_t at = 0; (at = text.find("\"path\"", at)) != string::npos;) {
            size_t a = text.find('"', at + 6), b = a == string::npos ? a : text.find('"', a + 1);
            if (b == string::npos) break;
            string p;
            for (size_t i = a + 1; i < b; ++i) { if (text[i] == '\\' && i + 1 < b) ++i; p += text[i]; }
            int len = MultiByteToWideChar(CP_UTF8, 0, p.data(), static_cast<int>(p.size()), nullptr, 0);
            wstring w(len, 0);
            MultiByteToWideChar(CP_UTF8, 0, p.data(), static_cast<int>(p.size()), &w[0], len);
            places.push_back(w);
            at = b;
        }
    }
    for (const wstring& p : places) {
        const wstring game = p + L"\\steamapps\\common\\Freedom Force";
        if (exists(game + L"\\" + kExe)) return game;
    }
    const wstring gog = registry(HKEY_LOCAL_MACHINE, L"SOFTWARE\\GOG.com\\Games\\1445250806", L"path");
    if (!gog.empty() && exists(gog + L"\\" + kExe)) return gog;
    return {};
}

vector<unsigned char> unzip(const vector<unsigned char>& zip, const char* name) {
    const auto u16 = [&](size_t at) { return static_cast<size_t>(zip[at] | zip[at + 1] << 8); };
    const auto u32 = [&](size_t at) { return u16(at) | u16(at + 2) << 16; };
    vector<unsigned char> out;
    if (zip.size() < 22) return out;
    size_t end = zip.size() - 22;
    while (end && u32(end) != 0x06054b50) --end;
    if (u32(end) != 0x06054b50) return out;
    size_t at = u32(end + 16);
    for (size_t n = u16(end + 10); n; --n) {
        if (at + 46 > zip.size() || u32(at) != 0x02014b50) return out;
        const size_t length = u16(at + 28), method = u16(at + 10), packed = u32(at + 20), size = u32(at + 24), local = u32(at + 42);
        if (at + 46 + length > zip.size()) return out;
        string path(zip.begin() + at + 46, zip.begin() + at + 46 + length);
        std::replace(path.begin(), path.end(), '\\', '/');
        if (!_stricmp(path.c_str(), name)) {
            if (local + 30 > zip.size() || size > 64u << 20) return out;
            const size_t from = local + 30 + u16(local + 26) + u16(local + 28);
            if (from > zip.size() || packed > zip.size() - from) return out;
            if (method == 0) out.assign(zip.begin() + from, zip.begin() + from + packed);
            else if (method == 8) {
                out.reserve(size);
                Inflate i{zip.data() + from, packed, 0, 0, 0, out, size};
                if (!i.run()) out.clear();
            }
            if (out.size() != size) out.clear();
            return out;
        }
        at += 46 + length + u16(at + 30) + u16(at + 32);
    }
    return out;
}
