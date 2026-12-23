// Runs the game's own text code with the plug-in, without starting the game.
//
// usage: engine_host.exe FFORCE_EXE GAME_DIR PLUGIN TEXT_FILE QUAD_FILE FOLDER   (see tests/test_engine.py)
//
// The sections of the executable are placed at their usual address and only the few libraries that the
// tested functions need are connected. Each line of TEXT_FILE is "s" or "c" for strings or captions, the
// key, a tab and the expected GB2312 text. QUAD_FILE receives the rectangles of the longest text, for
// tools/render_quads.py. QUAD_FILE.chars receives, for each of the five fonts, the place on the sheet of every
// character that the texts use. FOLDER holds Data with the installed files, and the current folder is set to it.
#include <windows.h>
#include <intrin.h>
#include <algorithm>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma warning(disable : 4731 4740)  // two tests set up a frame of the game by hand and take it down again

namespace {

int g_failed;

void Check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failed;
}

std::vector<char> ReadAll(const char* path) {
    std::vector<char> data;
    FILE* f;
    if (fopen_s(&f, path, "rb")) return data;
    fseek(f, 0, SEEK_END);
    data.resize(static_cast<size_t>(ftell(f)));
    fseek(f, 0, SEEK_SET);
    if (!data.empty() && fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
    fclose(f);
    return data;
}

constexpr DWORD IMAGE_ROOM = 0x400000;

// Windows may put its own data at the address the game needs. Start again with that room set aside.
int Restart() {
    char self[MAX_PATH];
    GetModuleFileNameA(nullptr, self, MAX_PATH);
    SetEnvironmentVariableA("ENGINE_HOST_CHILD", "1");
    STARTUPINFOA start{sizeof start};
    PROCESS_INFORMATION child;
    if (!CreateProcessA(self, GetCommandLineA(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr, nullptr, &start, &child)) return 1;
    VirtualAllocEx(child.hProcess, reinterpret_cast<void*>(0x400000), IMAGE_ROOM, MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    ResumeThread(child.hThread);
    WaitForSingleObject(child.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(child.hProcess, &code);
    return static_cast<int>(code);
}

int g_alerts;
void __cdecl Alert(const char* text, const char* detail, int) {
    ++g_alerts;
    std::printf("  the game reports: %s, %s\n", text, detail);
}

LONG WINAPI Crash(EXCEPTION_POINTERS* e) {
    std::printf("FAIL crash %08lX at %p, address %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress,
        reinterpret_cast<void*>(e->ExceptionRecord->ExceptionInformation[1]));
    HMODULE where = nullptr;
    char name[MAX_PATH] = "";
    GetModuleHandleExA(6, static_cast<const char*>(e->ExceptionRecord->ExceptionAddress), &where);
    GetModuleFileNameA(where, name, MAX_PATH);
    std::printf("  in %s +%lX\n", name, static_cast<DWORD>(reinterpret_cast<BYTE*>(e->ExceptionRecord->ExceptionAddress) - reinterpret_cast<BYTE*>(where)));
    const auto stack = reinterpret_cast<const DWORD*>(e->ContextRecord->Esp);
    for (int i = 0, n = 0; i < 400 && n < 12; ++i)
        if (stack[i] > 0x401000 && stack[i] < 0x6A9000) { std::printf("  [%d] %08lX\n", i, stack[i]); ++n; }
    ExitProcess(4);
}

void __stdcall Missing() {
    std::printf("FAIL the game called a function that is not connected, from %p\n", _ReturnAddress());
    ExitProcess(3);
}

bool Load(const std::vector<char>& file) {
    const auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(file.data());
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(file.data() + dos->e_lfanew);
    const auto base = reinterpret_cast<BYTE*>(0x400000);
    if (nt->OptionalHeader.SizeOfImage > IMAGE_ROOM) return false;
    if (VirtualAlloc(base, nt->OptionalHeader.SizeOfImage, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != base) return false;
    memcpy(base, file.data(), nt->OptionalHeader.SizeOfHeaders);
    const auto sections = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        memcpy(base + sections[i].VirtualAddress, file.data() + sections[i].PointerToRawData, sections[i].SizeOfRawData);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); d->Name; ++d) {
        const char* name = reinterpret_cast<const char*>(base + d->Name);
        const bool wanted = !_stricmp(name, "Standard.dll") || !_stricmp(name, "MSVCRT.dll") || !_stricmp(name, "MSVCP60.dll")
            || !_stricmp(name, "KERNEL32.dll");
        const HMODULE library = wanted ? LoadLibraryA(name) : nullptr;
        if (wanted && !library) {
            std::printf("cannot load %s: %lu\n", name, GetLastError());
            return false;
        }
        const auto places = reinterpret_cast<DWORD*>(base + d->FirstThunk);
        for (int i = 0; places[i]; ++i) {
            FARPROC f = nullptr;
            if (library && !(places[i] & 0x80000000)) f = GetProcAddress(library, reinterpret_cast<const char*>(base + places[i] + 2));
            places[i] = reinterpret_cast<DWORD>(f ? f : reinterpret_cast<FARPROC>(Missing));
        }
    }
    return true;
}

// ---------------------------------------------------------------- stand-ins for objects of the engine

struct Font {
    void* methods;
    void* texture;
    void* property;
    BYTE head[0x50];
    float scaleX, scaleY;
};
#define FIELD(object, offset, type) (*reinterpret_cast<type*>(reinterpret_cast<BYTE*>(object) + (offset)))

Font g_font[5];
Font* g_list[5];

struct Renderer {
    void** methods;
    int w, h;
} g_renderer;
int __fastcall RendererWidth(Renderer* r) { return r->w; }
int __fastcall RendererHeight(Renderer* r) { return r->h; }

struct Geometry {
    void** methods;
    int count;
    BYTE rest[0xDC - 8];
    BYTE* data;
};
void* __fastcall GeometryType(Geometry*) { return reinterpret_cast<void*>(0x7271F8); }
void __fastcall SetCount(Geometry* g, void*, int n) { g->count = n; }
int __fastcall GetCount(Geometry* g) { return g->count; }
void __fastcall SetTriangles(Geometry*, void*, int) {}

constexpr int BOX_CHARS = 4096;
float g_vertices[BOX_CHARS * 4][3], g_uv[BOX_CHARS * 4][2];

struct Text { char a; char* data; int length, reserved; };

struct Line { std::string text; float width; };

// Lay a text out in a box with the game's own function and return its lines.
std::vector<Line> Layout(Font* font, const std::string& text, float width) {
    static void* methods[32];
    for (auto& m : methods) m = reinterpret_cast<void*>(Missing);
    methods[1] = reinterpret_cast<void*>(GeometryType);
    methods[0x2C / 4] = reinterpret_cast<void*>(SetCount);
    methods[0x30 / 4] = reinterpret_cast<void*>(GetCount);
    methods[0x38 / 4] = reinterpret_cast<void*>(SetTriangles);
    static BYTE data[0x40];
    memset(data, 0, sizeof data);
    FIELD(data, 0x1C, void*) = g_vertices;
    FIELD(data, 0x28, void*) = g_uv;
    static Geometry geometry;
    memset(&geometry, 0, sizeof geometry);
    geometry.methods = methods;
    geometry.data = data;
    static BYTE box[0x200];
    memset(box, 0, sizeof box);
    FIELD(box, 0x14, void*) = &geometry;
    FIELD(box, 0xA0, void*) = &geometry;
    FIELD(box, 0x74, void*) = font;
    FIELD(box, 0x78, int) = BOX_CHARS;
    FIELD(box, 0x84, float) = 0.1f;
    FIELD(box, 0x88, float) = 0.9f;
    FIELD(box, 0x8C, float) = width;
    FIELD(box, 0x90, float) = 0.8f;
    FIELD(box, 0x98, int) = 200;

    Text value{};
    using Assign = Text*(__thiscall*)(Text*, const char*, int);
    reinterpret_cast<Assign>(0x4015F7)(&value, text.data(), static_cast<int>(text.size()));
    using Set = void(__thiscall*)(void*, Text*, int);
    reinterpret_cast<Set>(0x51BD4F)(box, &value, 0);

    std::vector<Line> lines;
    const int count = FIELD(box, 0x9C, int);
    const auto starts = FIELD(box, 0xB8, int*);
    const auto quads = FIELD(box, 0xA8, int*);
    const Text& kept = FIELD(box, 0x64, Text);
    for (int i = 0; i < count; ++i) {
        const int from = starts[i], to = i + 1 < count ? starts[i + 1] : kept.length;
        const int a = quads[i] , b = i + 1 < count ? quads[i + 1] : geometry.count;
        Line line{from <= to ? std::string(kept.data + from, kept.data + to) : std::string(), 0};
        if (b > a) line.width = g_vertices[b - 1][0] > g_vertices[b - 2][0] ? g_vertices[b - 1][0] : g_vertices[b - 2][0];
        lines.push_back(line);
    }
    return lines;
}

// Set a label of one line with the game's own function. The text starts at 0.1; `clip` cuts it off there.
void Label(Font* font, const std::string& text, int room, float clip) {
    static BYTE data[0x40];
    memset(data, 0, sizeof data);
    memset(g_vertices, 0, sizeof g_vertices);
    memset(g_uv, 0, sizeof g_uv);
    FIELD(data, 0x1C, void*) = g_vertices;
    FIELD(data, 0x28, void*) = g_uv;
    static Geometry geometry;
    geometry.data = data;
    static BYTE label[0x200];
    memset(label, 0, sizeof label);
    static void* children[3];
    children[0] = children;
    FIELD(label, 0x58, void*) = children;
    FIELD(label, 0x64, int) = room;
    FIELD(label, 0x6C, const char*) = text.c_str();
    FIELD(label, 0x70, int) = static_cast<int>(text.size());
    FIELD(label, 0x78, void*) = font;
    FIELD(label, 0x84, void*) = &geometry;
    FIELD(label, 0x88, float) = 0.1f;
    FIELD(label, 0x8C, float) = 0.2f;
    FIELD(label, 0x90, float) = clip > 0 ? 0.1f : -1.0f;
    FIELD(label, 0x94, float) = clip;
    FIELD(label, 0x98, float) = 0.0f;
    FIELD(label, 0x9C, float) = 1.0f;
    FIELD(label, 0xA1, bool) = true;
    (*reinterpret_cast<void(__thiscall**)(void*)>(0x6B0300))(label);
}

float Measure(Font* font, const char* text) {
    using Fn = float(__thiscall*)(Font*, const char*);
    return reinterpret_cast<Fn>(0x569540)(font, text);
}

// Ask for the captions of a film the way the game does: esi is the film, [ebp+C] its file.
BYTE g_film[0x200];
bool AskFilm(const char* file) {
    static const char* name;
    static float answer;
    static DWORD target;
    name = file;
    FIELD(g_film, 0xD4, void*) = nullptr;
    FIELD(g_film, 0xD8, int) = 0;
    target = 0x50C8C5 + 5 + *reinterpret_cast<DWORD*>(0x50C8C6);
    __asm {
        push esi
        push name
        push 0
        push 0
        push ebp
        mov ebp, esp
        lea esi, g_film
        push 0
        call target
        fstp answer
        pop ebp
        add esp, 12
        pop esi
    }
    return answer != 0;
}

bool High(char c) { return static_cast<unsigned char>(c) >= 0xA1; }

// Every line must begin and end at a character, fit into the box and keep the punctuation rules.
bool GoodLines(const std::vector<Line>& lines, const std::string& text, float right, std::string& why) {
    std::string all;
    for (size_t n = 0; n < lines.size(); ++n) {
        const auto& t = lines[n].text;
        all += t;
        size_t i = 0;
        while (i < t.size()) {
            if (High(t[i])) {
                if (i + 1 >= t.size() || !High(t[i + 1])) { why = "a character is cut in two"; return false; }
                i += 2;
            } else {
                ++i;
            }
        }
        if (lines[n].width > right + 0.002f) { why = "a line is too wide"; return false; }
        if (n && t.size() >= 2) {
            const unsigned code = static_cast<unsigned char>(t[0]) << 8 | static_cast<unsigned char>(t[1]);
            for (unsigned bad : {0xA3ACu, 0xA1A3u, 0xA1A2u, 0xA3BBu, 0xA3BAu, 0xA3BFu, 0xA3A1u, 0xA3A9u, 0xA1B7u, 0xA1B1u})
                if (code == bad) { why = "a line begins with a closing mark"; return false; }
        }
    }
    if (all != text) { why = "text is lost"; return false; }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc != 7) return 2;
    if (!GetEnvironmentVariableA("ENGINE_HOST_CHILD", nullptr, 0)) return Restart();
    SetUnhandledExceptionFilter(Crash);
    SetDllDirectoryA(argv[2]);
    if (!Load(ReadAll(argv[1]))) {
        std::printf("FAIL the executable cannot be placed\n");
        return 1;
    }
    *reinterpret_cast<void**>(0x6A9510) = reinterpret_cast<void*>(Alert);
    char path[MAX_PATH];
    GetFullPathNameA(argv[3], MAX_PATH, path, nullptr);
    const HMODULE plugin = LoadLibraryA(path);
    const auto apply = plugin ? reinterpret_cast<BOOL(WINAPI*)()>(GetProcAddress(plugin, "FfcnApply")) : nullptr;
    Check(apply != nullptr, "the plug-in loads");
    if (!apply) return 1;

    BYTE* const damaged = reinterpret_cast<BYTE*>(0x562991);
    const BYTE kept = *damaged;
    std::vector<BYTE> before(reinterpret_cast<BYTE*>(0x401000), reinterpret_cast<BYTE*>(0x6A9000));
    *damaged ^= 1;
    const BOOL refused = !apply();
    *damaged = kept;
    Check(refused && !memcmp(before.data(), reinterpret_cast<void*>(0x401000), before.size()), "an unknown executable is left alone");
    Check(apply() != FALSE, "the known executable is changed");

    // Start the file system and the picture reader the way the game does, after the set-up of its global objects.
    *reinterpret_cast<DWORD*>(0x72B664) = *reinterpret_cast<DWORD*>(0x72B668) = 0xFFFFFFFF;
    reinterpret_cast<void(__cdecl*)(DWORD, DWORD)>(0x64DC6E)(0x6F230C, 0x6F2310);
    reinterpret_cast<void(__cdecl*)(DWORD, DWORD)>(0x64DC6E)(0x6EA000, 0x6F2308);
    SetCurrentDirectoryA(argv[6]);
    using Assign = Text*(__thiscall*)(Text*, const char*, int);
    const auto assign = reinterpret_cast<Assign>(0x4015F7);
    Text here{}, none{}, data{}, extension{};
    assign(&here, argv[6], static_cast<int>(strlen(argv[6])));
    assign(&none, "", 0);
    assign(&data, "Data", 4);
    assign(&extension, ".ff", 3);
    void* files = nullptr;
    using Create = void*(__cdecl*)(void**, Text*, Text*);
    (*reinterpret_cast<Create*>(0x6A94D0))(&files, &here, &none);
    using InitPath = void(__thiscall*)(void*, Text*, Text*);
    (*reinterpret_cast<InitPath*>(0x6A94F0))(files, &data, &extension);
    static BYTE reader_[0x2E8];
    reinterpret_cast<void*(__thiscall*)(void*)>(0x640DB0)(reader_);
    FIELD(reader_, 0x2E0, void*) = **reinterpret_cast<void***>(0x6A94F4);
    FIELD(reader_, 0x2E4, void*) = **reinterpret_cast<void***>(0x6A94C4);
    *reinterpret_cast<void**>(0x727B84) = reader_;

    static void* methods[32];
    methods[0x54 / 4] = reinterpret_cast<void*>(RendererWidth);
    methods[0x58 / 4] = reinterpret_cast<void*>(RendererHeight);
    g_renderer = {methods, 1024, 768};
    static void* owner[3] = {nullptr, nullptr, &g_renderer};
    *reinterpret_cast<void***>(0x7219B0) = owner;

    for (int i = 0; i < 5; ++i) g_list[i] = g_font + i;
    *reinterpret_cast<Font***>(0x7220D4) = g_list;
    bool good = true;
    const DWORD sites[5] = {0x51B2C4, 0x51B2EA, 0x51B331, 0x51B3DA, 0x51B378};
    for (int i = 0; i < 5; ++i) {
        const DWORD target = sites[i] + 5 + *reinterpret_cast<DWORD*>(sites[i] + 1);
        using Init = bool(__thiscall*)(Font*, const char*, bool);
        reinterpret_cast<Init>(target)(g_list[i], "original.tga", i == 3);
        good = good && g_list[i]->texture && g_list[i]->property;
    }
    Check(good && !g_alerts, "the game loads the new sheets for all five fonts");

    Font* const font = g_list[2];
    font->scaleX = font->scaleY = 0.5f;
    const float one = Measure(font, "\xD6\xD0"), ten = Measure(font, "\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0\xD6\xD0");
    Check(one > 0.015f && one < 0.02f && std::fabs(ten - 10 * one) < 1e-5f, "a Chinese character is measured once");

    int texts = 0, bad = 0, broken = 0, solid = 0;
    std::string longest;
    std::string file;
    struct Entry { char kind; std::string key, text; };
    std::vector<Entry> entries;
    {
        const auto bytes = ReadAll(argv[4]);
        file.assign(bytes.begin(), bytes.end());
    }
    for (size_t at = 0; at < file.size();) {
        size_t end = file.find('\n', at);
        if (end == std::string::npos) end = file.size();
        const size_t tab = file.find('\t', at);
        const std::string text = file.substr(tab + 1, end - tab - 1);
        entries.push_back({file[at], file.substr(at + 1, tab - at - 1), text});
        at = end + 1;
        if (text.size() > longest.size()) longest = text;
        for (float width : {0.25f, 0.4f, 0.8f}) {
            std::string why;
            const auto lines = Layout(font, text, width);
            ++texts;
            broken += lines.size() > 1;
            // A Latin word that is wider than the line cannot be broken, in the original game either.
            float word = 0;
            for (size_t i = 0, n; i < text.size(); i += n + 1) {
                for (n = 0; i + n < text.size() && text[i + n] > ' '; ++n) {}
                if (n) word = (std::max)(word, Measure(font, text.substr(i, n).c_str()));
            }
            solid += word > width;
            if (!GoodLines(lines, text, word > width ? 1.0f : 0.1f + width, why)) {
                if (bad++ < 5) {
                    std::printf("  %s (width %.2f): %s\n", why.c_str(), width, text.c_str());
                    for (const auto& l : lines) std::printf("    [%s] %.4f\n", l.text.c_str(), l.width);
                }
            }
        }
    }
    std::printf("  %d layouts, %d with more than one line, %d with a word wider than the line, %d wrong\n", texts, broken, solid, bad);
    Check(broken > 0 && !bad, "every text is broken into lines correctly");

    {
        const std::string text = "A\xD6\xD0 \xCE\xC4";  // one letter, a character, a blank, a character
        const int room = 9;
        Label(font, text, room, -1);
        const float* quad = g_vertices[4 * 4];  // the first byte of the last character
        const float end = g_vertices[5 * 4 + 1][0];
        Check(std::fabs(end - 0.1f - Measure(font, text.c_str())) < 0.002f, "a label is as wide as it is measured");
        Check(quad[3] - quad[0] > 0.015f && g_uv[4 * 4 + 1][0] > g_uv[4 * 4][0] && g_vertices[5 * 4 + 1][0] - g_vertices[5 * 4][0] < 1e-4f,
            "the first byte draws the character and the second one nothing");
        bool shown = true;
        for (Font* f : g_list) {
            f->scaleX = f->scaleY = 0.5f;
            Label(f, "?", 4, -1);
            const float mark[2] = {g_uv[0][0], g_uv[0][1]};
            Label(f, "\xD6\xD0", 4, -1);
            shown = shown && (g_uv[0][0] != mark[0] || g_uv[0][1] != mark[1]);
        }
        Check(shown, "every font has Chinese characters");
        std::vector<unsigned short> codes;
        for (const auto& e : entries) {
            for (size_t i = 0; i < e.text.size(); ++i) {
                const unsigned char c = static_cast<unsigned char>(e.text[i]);
                if (High(e.text[i]) && i + 1 < e.text.size()) codes.push_back(static_cast<unsigned short>(c << 8 | static_cast<unsigned char>(e.text[++i])));
                else if (c > ' ') codes.push_back(c);
            }
        }
        std::sort(codes.begin(), codes.end());
        codes.erase(std::unique(codes.begin(), codes.end()), codes.end());
        FILE* out;
        if (fopen_s(&out, (std::string(argv[5]) + ".chars").c_str(), "wb")) return 1;
        for (Font* f : g_list) {
            for (const unsigned short code : codes) {
                std::string letter;
                if (code > 0xFF) letter += static_cast<char>(code >> 8);
                letter += static_cast<char>(code & 0xFF);
                Label(f, letter, 4, -1);
                const float place[4] = {g_uv[3][0], g_uv[3][1], g_uv[1][0], g_uv[1][1]};
                fwrite(&code, sizeof code, 1, out);
                fwrite(place, sizeof place, 1, out);
            }
        }
        fclose(out);
        Label(font, text, room, 0.12f);
        bool finite = true, inside = true;
        for (int i = 0; i < room * 4; ++i) {
            finite = finite && std::isfinite(g_vertices[i][0]) && std::isfinite(g_uv[i][0]) && std::isfinite(g_uv[i][1]);
            inside = inside && g_vertices[i][0] < 0.2f;
        }
        Check(finite && inside, "a label that is cut off has valid corners");
    }

    {
        // Names that are written in the program: shown in Chinese, kept in English.
        for (const char* name : {"campaign mission", "dangerroom", "player 1"}) {
            const float width = Measure(font, name);
            Label(font, name, 12, -1);
            const int last = *name == 'c' ? 7 : *name == 'd' ? 9 : 5;  // of the Chinese name
            Check(std::fabs(g_vertices[last * 4 + 1][0] - 0.1f - width) < 0.003f && width < 0.1f, name);
            const auto lines = Layout(font, name, 0.8f);
            Check(lines.size() == 1 && lines[0].text != name, "the same in a box");
        }
    }

    // the camera: call the two replaced readers with a cvar that gives 0.4 pi and 0.75
    const auto lines43 = Layout(font, "\xD6\xD0\xD6\xD0", 0.4f);
    g_renderer.w = 1920;
    g_renderer.h = 1080;
    static float cvar;
    BYTE* const reader = reinterpret_cast<BYTE*>(0x40AEC0);  // fld [cvar]; ret 4
    reader[0] = 0xD9; reader[1] = 0x05;
    *reinterpret_cast<float**>(reader + 2) = &cvar;
    reader[6] = 0xC2; reader[7] = 4; reader[8] = 0;
    using Read = float(__thiscall*)(void*, const char*);
    const auto fov = reinterpret_cast<Read>(0x4BE146 + 5 + *reinterpret_cast<DWORD*>(0x4BE147));
    const auto aspect = reinterpret_cast<Read>(0x4BE15A + 5 + *reinterpret_cast<DWORD*>(0x4BE15B));
    cvar = 1.2566371f;
    const float angle = fov(nullptr, "CAM_FOV");
    cvar = 0.75f;
    const float ratio = aspect(nullptr, "CAM_ASPECT");
    Check(std::fabs(ratio - 0.5625f) < 1e-5f, "the camera uses the proportions of the screen");
    Check(std::fabs(std::tan(angle / 2) * ratio - std::tan(1.2566371f / 2) * 0.75f) < 1e-5f, "the vertical view stays the same");
    Check(std::fabs(**reinterpret_cast<float**>(0x5141D4) - 0.5625f) < 1e-5f && std::fabs(**reinterpret_cast<float**>(0x514194) - 1.7777778f) < 1e-5f,
        "turned parts of the interface use the proportions of the screen");
    Check(*reinterpret_cast<float*>(0x6A9828) == 0.75f, "the shared constant 0.75 is untouched");
    // the farthest distance of the camera, and a new camera after a mission with a limit of its own
    const auto farthest = reinterpret_cast<Read>(0x4BF5DB + 5 + *reinterpret_cast<DWORD*>(0x4BF5DC));
    cvar = 200;
    Check(farthest(nullptr, "CAM_MAX_ZOOM") == 500, "the camera can go farther away");
    cvar = 185;
    Check(farthest(nullptr, "CAM_MAX_ZOOM") == 185, "a mission can keep the camera near");
    cvar = 900;
    Check(farthest(nullptr, "CAM_MAX_ZOOM") == 900, "a farther distance of the player stays");
    static BYTE camera[0x100];
    static int interpreter;
    *reinterpret_cast<void**>(0x71A5C4) = &interpreter;
    BYTE* const writer = reinterpret_cast<BYTE*>(0x40B5B0);  // mov eax, [esp+8]; mov [cvar], eax; ret 8
    const BYTE WRITER[4] = {0x8B, 0x44, 0x24, 0x08};
    std::memcpy(writer, WRITER, 4);
    writer[4] = 0xA3;
    *reinterpret_cast<float**>(writer + 5) = &cvar;
    writer[9] = 0xC2; writer[10] = 8; writer[11] = 0;
    using Start = void(__thiscall*)(void*);
    const auto begin = reinterpret_cast<Start>(0x4BE04F + 5 + *reinterpret_cast<DWORD*>(0x4BE050));
    cvar = 185;
    begin(camera);
    Check(cvar == 200 && *reinterpret_cast<float*>(camera + 0x20) == 500 && *reinterpret_cast<float*>(camera + 0x1C) == 200,
        "a new camera forgets the limit of the mission before");
    const auto lines169 = Layout(font, "\xD6\xD0\xD6\xD0", 0.4f);
    Check(std::fabs((lines169[0].width - 0.1f) / (lines43[0].width - 0.1f) - 0.75f) < 0.01f, "letters keep their shape on a wide screen");

    {
        // The key of an action without a key, with the byte before the keys set, and a key that is pressed.
        static BYTE keyboard[0x400];
        *reinterpret_cast<void**>(0x725598) = keyboard;
        const auto pressed = reinterpret_cast<int(__cdecl*)(int)>(0x56DEF4);
        keyboard[0xB] = 1;
        keyboard[0xC + 30] = 0x80;
        Check(pressed(-1) == 0 && pressed(30) == 1 && pressed(31) == 0, "an action without a key is never pressed");
    }

    {
        // The game's own lines that turn counts of the mouse into a way, up to the point behind them.
        static BYTE mouse[0x400];
        *reinterpret_cast<void**>(0x725598) = mouse;
        FIELD(mouse, 0x328, int) = 100;
        FIELD(mouse, 0x32C, int) = -50;
        BYTE* const behind = reinterpret_cast<BYTE*>(0x569DCA);
        const BYTE next[6] = {behind[0], behind[1], behind[2], behind[3], behind[4], behind[5]};
        const BYTE leave[2] = {0xC9, 0xC3};
        memcpy(behind, leave, 2);
        static float x, y;
        static float options[8] = {0, 0, 0, 0.002f};
        static DWORD start = 0x569DA8;
        __asm {
            push edi
            push offset back
            push ebp
            mov ebp, esp
            sub esp, 0x60
            lea edi, options
            jmp start
        back:
            pop edi
            // the frame is gone but its values are still below the stack
            mov eax, [esp - 0x0C - 0x38]
            mov x, eax
            mov eax, [esp - 0x0C - 8]
            mov y, eax
        }
        memcpy(behind, next, 6);
        DEVMODEW mode{};
        mode.dmSize = sizeof mode;
        EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &mode);
        int step = 10;
        SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &step, 0);
        const float pixels = x * mode.dmPelsWidth, down = y * mode.dmPelsHeight;
        std::printf("  100 and -50 counts move the pointer by %.1f and %.1f pixels, Windows speed %d\n", pixels, down, step);
        Check(std::fabs(pixels + 2 * down) < 0.1f && (step != 10 || std::fabs(pixels - 100) < 0.1f), "the pointer goes as far as on the desktop");
    }

    {
        // The game asks for the captions of a film: esi is the film, [ebp+C] its file.
        int shown = 0, tall = 0;
        Check(!AskFilm("Art/library/cut_scenes/credits/scene.nif"), "a film without speech has no captions");
        struct Caption { float time; const char* key; };
        for (const char* name : {"start", "end", "Alchemiss", "Eldiablo", "Eve", "Law", "Manbot", "Manowar", "Mentor", "Minute_Man", "The_Ant", "The_Bullet"}) {
            const std::string where = std::string("Art\\library\\cut_scenes\\") + name + "\\scene.nif";
            if (!AskFilm(where.c_str())) continue;
            const auto captions = FIELD(g_film, 0xD4, const Caption*);
            const int count = FIELD(g_film, 0xD8, int);
            ++shown;
            for (int i = 0; i < count; ++i)
                for (const auto& e : entries)
                    if (e.kind == 's' && e.key == captions[i].key && Layout(font, e.text, 0.7f).size() > 4) ++tall;
        }
        Check(shown == 12 && !tall, "twelve films have captions, and each fits into four lines");
    }

    {
        const int bytes = static_cast<int>(longest.size());
        Layout(font, longest, 0.35f);
        FILE* f;
        if (fopen_s(&f, argv[5], "wb")) return 1;
        fwrite(&bytes, 4, 1, f);
        fwrite(g_vertices, sizeof g_vertices[0], bytes * 4, f);
        fwrite(g_uv, sizeof g_uv[0], bytes * 4, f);
        fclose(f);
    }

    {
        // One picture is in the archive and beside it, another one only in the archive.
        const HMODULE standard = GetModuleHandleA("Standard.dll");
        const auto open = reinterpret_cast<void**(__thiscall*)(void*, void**, Text*, int)>(GetProcAddress(standard,
            "?openRead@CFileFactory@ig@@QAE?AV?$TRefPointer@VCStream@ig@@@2@ABV?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@H@Z"));
        const char* const pictures[] = {"Art/library/both.tga", "Art/library/packed.tga"};
        char first[2][7] = {};
        for (int i = 0; i < 2; ++i) {
            Text name{};
            assign(&name, pictures[i], static_cast<int>(strlen(pictures[i])));
            void* stream = nullptr;
            if (open) open(files, &stream, &name, 0);
            using ReadBytes = unsigned(__thiscall*)(void*, void*, unsigned);
            if (stream) (*reinterpret_cast<ReadBytes**>(stream))[3](stream, first[i], 5);
        }
        Check(!strcmp(first[0], "loose") && !strcmp(first[1], "packe"),
            "a picture in a folder takes the place of the packed one");

        static BYTE loader[0x100];
        reinterpret_cast<void*(__thiscall*)(void*)>(0x409D80)(loader);
        reinterpret_cast<bool(__thiscall*)(void*)>(0x409F22)(loader);
        std::string names;
        for (auto t = FIELD(loader, 0x24, Text*); t != FIELD(loader, 0x28, Text*); ++t) names += std::string(t->data) + ' ';
        std::printf("  languages: %s\n", names.c_str());
        const auto start = reinterpret_cast<void(__thiscall*)(void*, const char*)>(0x4033CB + 5 + *reinterpret_cast<DWORD*>(0x4033CC));
        start(loader, "ENGLISH");
        Text current{};
        reinterpret_cast<Text*(__cdecl*)(Text*)>(0x40A384)(&current);
        Check(current.data && !strcmp(current.data, "chinese"), "the game chooses the Chinese files on its own");
        Text picture{};
        reinterpret_cast<Text*(__cdecl*)(Text*)>(0x50BCDD + 5 + *reinterpret_cast<DWORD*>(0x50BCDE))(&picture);
        reinterpret_cast<Text*(__cdecl*)(Text*)>(0x40A384)(&current);
        Check(!strcmp(picture.data, "english") && !strcmp(current.data, "chinese"), "the loading picture is found");

        int wrong = 0;
        for (const auto& e : entries) {
            Text key{}, value{};
            assign(&key, e.key.data(), static_cast<int>(e.key.size()));
            assign(&value, "", 0);
            if (e.kind == 's') {
                reinterpret_cast<Text*(__cdecl*)(Text*, Text*)>(0x40A3BC)(&value, &key);
            } else {
                float seconds;
                reinterpret_cast<bool(__cdecl*)(Text*, Text*, float*)>(0x40A526)(&key, &value, &seconds);
            }
            if (!value.data || e.text + ' ' != value.data) {
                if (wrong++ < 5) std::printf("  %s: %s\n", e.key.c_str(), value.data ? value.data : "(nothing)");
            }
        }
        std::printf("  %zu entries, %d wrong\n", entries.size(), wrong);
        Check(!entries.empty() && !wrong, "the game reads every translated entry");
        Text speech{}, sound{};
        assign(&speech, "SPEECH_PS_MAJOR PAIN_02", 23);
        assign(&sound, "", 0);
        reinterpret_cast<Text*(__cdecl*)(Text*, Text*)>(0x40A468)(&sound, &speech);
        Check(sound.data && !strcmp(sound.data, "speech\\english\\PSMP02.mp3"), "the recordings are found");
    }

    std::printf("%d failed\n", g_failed);
    TerminateProcess(GetCurrentProcess(), g_failed ? 1 : 0);  // without the game's own cleaning up
}
