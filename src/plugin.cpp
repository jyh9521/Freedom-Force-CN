// dinput.dll beside fforce.exe: passes DirectInput on to Windows, and teaches the game to show Chinese text
// and to use the real proportions of the screen.
//
// Every place in the game that is changed is compared with the expected bytes first. When one of them
// differs, nothing at all is changed.
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "font_table.h"
#include "layout.h"

namespace {

using std::uintptr_t;
using layout::Part;

// ---------------------------------------------------------------- the game's own data and functions

struct Font {              // CFont
    void* vtable;          // +00
    void* texture;         // +04
    void* property;        // +08
    float average;         // +0C  mean width
    float height;          // +10
    float heightV;         // +14  the same in the texture
    float spacing;         // +18
    int cellW, cellH;      // +1C
    float unknown24, unknown28;
    void* widthsAlloc;     // +2C
    float* widths;         // +30  224 values
    void* widthsEnd[2];
    void* cornersAlloc;    // +3C
    float (*corners)[2];   // +40
    void* cornersEnd[2];
    void* spansAlloc;      // +4C
    float* spans;          // +50  widths in the texture
    void* spansEnd[2];
    float scaleX, scaleY;  // +5C
};
static_assert(sizeof(Font) == 0x64 && offsetof(Font, widths) == 0x30 && offsetof(Font, spans) == 0x50 && offsetof(Font, scaleX) == 0x5C, "layout of CFont");

struct Text {  // std::string of MSVCP60
    char allocator;
    char* data;
    int length;
    int reserved;
};

constexpr int LETTERS = 224;  // the arrays of a font begin with the blank, 0x20
constexpr float SLIVER = 1e-5f;  // width of a byte that shows nothing; the game divides by widths when it cuts text off

Font**& g_fonts = *reinterpret_cast<Font***>(0x7220D4);

using InitFn = bool(__thiscall*)(Font*, const char*, bool);
using QuadFn = void(__thiscall*)(Font*, char, void*, int, bool);
using FindFn = int(__thiscall*)(const Text*, const char*, int, int);
using EraseFn = void*(__thiscall*)(Text*, int, int);
using AssignFn = Text*(__thiscall*)(Text*, const char*, int);
using LanguageFn = void(__thiscall*)(void*, const char*);
using CurrentFn = Text*(__cdecl*)(Text*);
using CvarFn = float(__thiscall*)(void*, const char*);
using SizeFn = int(__thiscall*)(void*);

const auto GameInit = reinterpret_cast<InitFn>(0x569004);
const auto GameQuad = reinterpret_cast<QuadFn>(0x56947D);
const auto GameErase = reinterpret_cast<EraseFn>(0x401320);
const auto GameAssign = reinterpret_cast<AssignFn>(0x4015F7);
const auto GameLanguage = reinterpret_cast<LanguageFn>(0x40A215);
const auto GameCurrent = reinterpret_cast<CurrentFn>(0x40A384);
const auto GameCvar = reinterpret_cast<CvarFn>(0x40AEC0);

// ---------------------------------------------------------------- screen proportions

constexpr float NORMAL = 0.75f;  // height by width the game was made for
float g_aspect = NORMAL;
float g_inverse = 1 / NORMAL;
float g_narrow = 1;  // applied to text, so that letters keep their shape on a wide screen
bool g_wide = true;

float ScreenAspect() {
    int w = 0, h = 0;
    const auto owner = *reinterpret_cast<BYTE**>(0x7219B0);
    const auto renderer = owner ? *reinterpret_cast<void***>(owner + 8) : nullptr;
    if (renderer) {
        const auto methods = static_cast<SizeFn*>(*renderer);
        w = methods[0x54 / 4](renderer);
        h = methods[0x58 / 4](renderer);
    }
    if (w <= 0 || h <= 0) return NORMAL;
    const float r = static_cast<float>(h) / static_cast<float>(w);
    return r > 0.3f && r < 1.0f ? r : NORMAL;  // the game has its own rule for three screens side by side
}

void RefillFonts();

void UpdateAspect() {
    const float r = g_wide ? ScreenAspect() : NORMAL;
    if (r == g_aspect) return;
    g_aspect = r;
    g_inverse = 1 / r;
    g_narrow = r < NORMAL ? r / NORMAL : 1;
    RefillFonts();
}

// The game keeps the horizontal angle of the camera and derives the vertical one. On a wide screen the
// vertical angle stays what it was, and more is visible at the sides.
float __fastcall CameraFov(void* cvar, void*, const char* name) {
    const float angle = GameCvar(cvar, name);
    UpdateAspect();
    if (g_aspect >= NORMAL || angle <= 0 || angle >= 3) return angle;
    return 2 * std::atan(std::tan(angle / 2) * NORMAL / g_aspect);
}

float __fastcall CameraAspect(void* cvar, void*, const char* name) {
    const float value = GameCvar(cvar, name);
    return value == NORMAL ? g_aspect : value;
}

// ---------------------------------------------------------------- fonts

struct Glyph {
    float u, v, span, width;  // width is in 640ths of the screen at scale 1, before narrowing
    bool known;
};

struct Sheet {
    Glyph letters[LETTERS];
    Glyph hanzi[94][94];
    float heightV;
};

Sheet g_sheet, g_statusSheet;

struct Slot {
    Font* font;
    const Sheet* sheet;
} g_slots[5];

template <size_t N>
void FillSheet(Sheet& sheet, const GlyphPlace (&places)[N], float w, float h) {
    const float unit = LINE_H / CELL_H / 640;
    sheet.heightV = CELL_H / h;
    for (auto& g : sheet.letters) g = {0, 0, 0, SPACE_W * unit, false};
    for (const auto& p : places) {
        const Glyph g{p.x / w, p.y / h, p.width / w, p.width * unit, true};
        if (p.code < 0x100) sheet.letters[p.code - 0x20] = g;
        else sheet.hanzi[(p.code >> 8) - 0xA1][(p.code & 0xFF) - 0xA1] = g;
    }
    for (int i = 0x7F - 0x20; i < LETTERS; ++i) sheet.letters[i].width = 0;
}

void FillFont(Font* font, const Sheet& sheet) {
    float sum = 0;
    for (int i = 0; i < LETTERS; ++i) {
        const Glyph& g = sheet.letters[i];
        font->corners[i][0] = g.u;
        font->corners[i][1] = g.v;
        font->spans[i] = g.span;
        font->widths[i] = g.width * g_narrow;
        if (i < 0x7F - 0x20) sum += font->widths[i];
    }
    font->average = sum / (0x7F - 0x20);
    font->height = LINE_H / 480;
    font->heightV = sheet.heightV;
    font->spacing = 0.0005f;
}

void RefillFonts() {
    for (const auto& s : g_slots)
        if (s.font) FillFont(s.font, *s.sheet);
}

const Sheet* SheetOf(const Font* font) {
    for (const auto& s : g_slots)
        if (s.font == font) return s.sheet;
    return nullptr;
}

bool __fastcall InitFont(Font* font, void*, const char* path, bool fixed) {
    int index = 0;
    while (index < 5 && g_fonts[index] != font) ++index;
    if (index == 5) return GameInit(font, path, fixed);
    const char* own = index < 2 ? "Art\\library\\interface_elements\\font_zh_large.tga"
        : index == 3 ? "Art\\library\\interface_elements\\font_zh_status.tga"
                     : "Art\\library\\interface_elements\\font_zh_small.tga";
    g_slots[index] = {};
    if (!GameInit(font, own, false)) return GameInit(font, path, fixed);
    UpdateAspect();
    g_slots[index] = {font, index == 3 ? &g_statusSheet : &g_sheet};
    FillFont(font, *g_slots[index].sheet);
    return true;
}

// The glyph of one byte. The first byte of a character carries all of it, the second one shows nothing.
const Glyph& GlyphAt(const Sheet& sheet, const char* start, const char* at, const char* end) {
    static const Glyph none{0, 0, 0, SLIVER, false};
    switch (layout::PartOf(start, at, end)) {
    case Part::Lead: {
        const int row = static_cast<unsigned char>(at[0]) - 0xA1, column = static_cast<unsigned char>(at[1]) - 0xA1;
        if (row < 94 && column < 94 && sheet.hanzi[row][column].known) return sheet.hanzi[row][column];
        return sheet.letters['?' - 0x20];
    }
    case Part::Trail:
    case Part::Orphan:
        return none;
    default: {
        const unsigned char c = static_cast<unsigned char>(*at);
        return sheet.letters[c < 0x20 ? 0 : c - 0x20];
    }
    }
}

// CFont::getWidth
float __fastcall Measure(const Font* font, void*, const char* text) {
    const Sheet* sheet = SheetOf(font);
    const char* end = text + std::strlen(text);
    float sum = 0;
    for (const char* p = text; p < end; ++p) {
        if (sheet) {
            const float width = GlyphAt(*sheet, text, p, end).width;
            sum += width * g_narrow * font->scaleX + (width > SLIVER ? font->spacing : 0);
        } else {
            const unsigned char c = static_cast<unsigned char>(*p);
            sum += font->widths[(c < 0x20 ? 0x7D : c) - 0x20] * font->scaleX + font->spacing;
        }
    }
    return sum;
}

// CFont::setQuad for the byte at `at` of a text. `vertices` is false when the caller places the corners.
void SetQuad(Font* font, const char* start, const char* at, const char* end, BYTE* geometry, int index, bool vertices) {
    const Sheet* sheet = SheetOf(font);
    if (!sheet) {
        GameQuad(font, *at, geometry, index, vertices);
        return;
    }
    const Glyph& g = GlyphAt(*sheet, start, at, end);
    const auto data = *reinterpret_cast<BYTE**>(geometry + 0xDC);
    const auto uv = reinterpret_cast<float(*)[2]>(*reinterpret_cast<BYTE**>(data + 0x28)) + index * 4;
    const float right = g.u + g.span, bottom = g.v + (g.known ? font->heightV : 0);
    uv[0][0] = g.u;   uv[0][1] = bottom;
    uv[1][0] = right; uv[1][1] = bottom;
    uv[2][0] = right; uv[2][1] = g.v;
    uv[3][0] = g.u;   uv[3][1] = g.v;
    if (!vertices) return;
    const auto corner = reinterpret_cast<float(*)[3]>(*reinterpret_cast<BYTE**>(data + 0x1C)) + index * 4;
    if (index > 0) corner[0][0] = corner[3][0] = corner[-3][0] + (g.width > SLIVER ? font->spacing : 0);
    corner[1][0] = corner[2][0] = corner[0][0] + g.width * g_narrow * font->scaleX;
    corner[0][1] = corner[1][1] = corner[2][1] + font->scaleY * font->height;
}

// ---------------------------------------------------------------- places where the game handles single bytes

// The text of a label: `base` is the whole text and `index` the byte.
void __cdecl LabelQuad(Font* font, const char* base, int index, BYTE* geometry) {
    SetQuad(font, base, base + index, base + std::strlen(base), geometry, index, true);
}

__declspec(naked) void LabelThunk() {
    __asm {
        // at the call: [esp+4] byte, [esp+8] geometry, [esp+C] index, [esp+10] vertices
        push dword ptr [esp + 8]
        push dword ptr [esp + 0x10]
        push dword ptr [ebp - 4]
        push ecx
        call LabelQuad
        add esp, 0x10
        ret 0x10
    }
}

const char* LinePart(const Text* line, int index, const char*& start, const char*& end) {
    static const char empty[2] = {' ', 0};
    if (!line->data || index < 0 || index >= line->length) {
        start = empty;
        end = empty + 1;
        return empty;
    }
    start = line->data;
    end = line->data + line->length;
    return start + index;
}

void __cdecl LineQuad(Font* font, const Text* line, int index, BYTE* geometry, int quad) {
    const char *start, *end;
    const char* at = LinePart(line, index, start, end);
    SetQuad(font, start, at, end, geometry, quad, false);
}

__declspec(naked) void LineThunk() {
    __asm {
        push dword ptr [esp + 0xC]
        push dword ptr [esp + 0xC]
        push dword ptr [ebp + 8]
        lea eax, [ebp - 0x4C]
        push eax
        push ecx
        call LineQuad
        add esp, 0x14
        ret 0x10
    }
}

// The width of one byte of a line. `widths` is the vector at font +2C.
const float* __cdecl LineWidth(BYTE* widths, const Text* line, int index) {
    static float result;
    const auto font = reinterpret_cast<Font*>(widths - 0x2C);
    const char *start, *end;
    const char* at = LinePart(line, index, start, end);
    if (const Sheet* sheet = SheetOf(font)) {
        result = GlyphAt(*sheet, start, at, end).width * g_narrow;
    } else {
        const unsigned char c = static_cast<unsigned char>(*at);
        result = font->widths[(c < 0x20 ? 0x7D : c) - 0x20];
    }
    return &result;
}

__declspec(naked) void WidthThunk() {
    __asm {
        push dword ptr [ebp + 8]
        lea eax, [ebp - 0x4C]
        push eax
        push ecx
        call LineWidth
        add esp, 0xC
        ret 4
    }
}

// The search for the next blank when a text is broken into lines.
int __fastcall FindBreak(const Text* text, void*, const char*, int from, int) {
    return text->data ? layout::PieceEnd(text->data, text->length, from) : -1;
}

// Text that is too long for its box loses its beginning. Do not cut a character in two.
void* __fastcall DropStart(Text* text, void*, int from, int count) {
    if (text->data && from == 0 && count > 0 && count < text->length
        && layout::PartOf(text->data, text->data + count, text->data + text->length) == Part::Trail) ++count;
    return GameErase(text, from, count);
}

// ---------------------------------------------------------------- language

constexpr char LANGUAGE[] = "chinese";

void __fastcall SetLanguage(BYTE* loader, void*, const char* name) {
    const auto first = *reinterpret_cast<Text**>(loader + 0x24), last = *reinterpret_cast<Text**>(loader + 0x28);
    for (const Text* t = first; t != last; ++t)
        if (t->data && !_stricmp(t->data, LANGUAGE)) {
            GameLanguage(loader, LANGUAGE);
            return;
        }
    GameLanguage(loader, name);
}

// The loading picture is chosen by the name of the language. The Chinese one replaces the English one.
Text* __cdecl PictureLanguage(Text* result) {
    GameCurrent(result);
    if (result->data && !_stricmp(result->data, LANGUAGE)) GameAssign(result, "english", 7);
    return result;
}

const char DISTANCE[] = "%d \xC3\xD7";  // metres

// ---------------------------------------------------------------- changing the game

enum class Kind { Call, Jump, Address };

struct Change {
    DWORD at;             // address of the instruction, or of the operand for Kind::Address
    Kind kind;
    DWORD old;            // the target or the address that is there now
    const void* value;
};

template <class T>
const void* P(T* p) { return reinterpret_cast<const void*>(p); }

const Change CHANGES[] = {
    {0x4033CB, Kind::Call, 0x40A215, P(SetLanguage)},
    {0x50BCDD, Kind::Call, 0x40A384, P(PictureLanguage)},
    {0x5502C6, Kind::Address, 0x70CACC, DISTANCE},
    {0x51B2C4, Kind::Call, 0x569004, P(InitFont)},
    {0x51B2EA, Kind::Call, 0x569004, P(InitFont)},
    {0x51B331, Kind::Call, 0x569004, P(InitFont)},
    {0x51B378, Kind::Call, 0x569004, P(InitFont)},
    {0x51B3DA, Kind::Call, 0x569004, P(InitFont)},
    {0x519F36, Kind::Call, 0x56947D, P(LabelThunk)},
    {0x51C354, Kind::Call, 0x56947D, P(LineThunk)},
    {0x51C2C1, Kind::Call, 0x51ADA6, P(WidthThunk)},
    {0x51BFD2, Kind::Call, 0x40148E, P(FindBreak)},
    {0x51BE47, Kind::Call, 0x401320, P(DropStart)},
    {0x569540, Kind::Jump, 0, P(Measure)},
    {0x4BE146, Kind::Call, 0x40AEC0, P(CameraFov)},
    {0x4BE15A, Kind::Call, 0x40AEC0, P(CameraAspect)},
    // pictures of figures in the interface, and turned parts of the interface
    {0x511C03, Kind::Address, 0x6A9828, &g_aspect},
    {0x5141D4, Kind::Address, 0x6A9828, &g_aspect},
    {0x514238, Kind::Address, 0x6A9828, &g_aspect},
    {0x51429D, Kind::Address, 0x6A9828, &g_aspect},
    {0x514317, Kind::Address, 0x6A9828, &g_aspect},
    {0x562856, Kind::Address, 0x6A9828, &g_aspect},
    {0x5628BA, Kind::Address, 0x6A9828, &g_aspect},
    {0x56291F, Kind::Address, 0x6A9828, &g_aspect},
    {0x562991, Kind::Address, 0x6A9828, &g_aspect},
    {0x514194, Kind::Address, 0x6B003C, &g_inverse},
    {0x562816, Kind::Address, 0x6B003C, &g_inverse},
};
const BYTE MEASURE_HEAD[5] = {0x55, 0x8B, 0xEC, 0x51, 0x53};

bool Matches() {
    for (const auto& c : CHANGES) {
        const auto p = reinterpret_cast<const BYTE*>(static_cast<uintptr_t>(c.at));
        DWORD operand;
        switch (c.kind) {
        case Kind::Call:
            std::memcpy(&operand, p + 1, 4);
            if (p[0] != 0xE8 || c.at + 5 + operand != c.old) return false;
            break;
        case Kind::Jump:
            if (std::memcmp(p, MEASURE_HEAD, 5)) return false;
            break;
        case Kind::Address:
            std::memcpy(&operand, p, 4);
            if (operand != c.old) return false;
            break;
        }
    }
    return true;
}

bool Mapped(DWORD at) {
    MEMORY_BASIC_INFORMATION info;
    return VirtualQuery(reinterpret_cast<void*>(static_cast<uintptr_t>(at)), &info, sizeof info) && info.State == MEM_COMMIT
        && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD));
}

bool g_done;

bool Apply() {
    if (g_done) return true;
    for (const auto& c : CHANGES)
        if (!Mapped(c.at)) return false;
    if (!Matches()) return false;
    constexpr DWORD FROM = 0x401000, SIZE = 0x2A8000;
    DWORD old;
    if (!VirtualProtect(reinterpret_cast<void*>(FROM), SIZE, PAGE_EXECUTE_READWRITE, &old)) return false;
    FillSheet(g_sheet, SHEET, SHEET_W, SHEET_H);
    FillSheet(g_statusSheet, STATUS_SHEET, STATUS_W, STATUS_H);
    for (const auto& c : CHANGES) {
        const auto p = reinterpret_cast<BYTE*>(static_cast<uintptr_t>(c.at));
        DWORD operand = static_cast<DWORD>(reinterpret_cast<uintptr_t>(c.value));
        if (c.kind == Kind::Address) {
            std::memcpy(p, &operand, 4);
        } else {
            operand -= c.at + 5;
            p[0] = c.kind == Kind::Jump ? 0xE9 : 0xE8;
            std::memcpy(p + 1, &operand, 4);
        }
    }
    VirtualProtect(reinterpret_cast<void*>(FROM), SIZE, old, &old);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(FROM), SIZE);
    g_done = true;
    return true;
}

// The Steam copy of the game unpacks its code after this library is loaded. Its start-up code then calls
// these two functions, and the changes are made at that moment.
struct Import {
    const char* name;
    void** place;
    void* original;
} g_imports[2] = {{"GetStartupInfoA", nullptr, nullptr}, {"GetModuleHandleA", nullptr, nullptr}};

void SetImport(void** place, void* value) {
    DWORD old;
    if (!VirtualProtect(place, sizeof value, PAGE_READWRITE, &old)) return;
    *place = value;
    VirtualProtect(place, sizeof value, old, &old);
}

void Retry() {
    if (g_done || !Apply()) return;
    for (const auto& i : g_imports)
        if (i.place) SetImport(i.place, i.original);
}

void WINAPI StartupInfoHook(STARTUPINFOA* info) {
    Retry();
    reinterpret_cast<decltype(&GetStartupInfoA)>(g_imports[0].original)(info);
}

HMODULE WINAPI ModuleHandleHook(const char* name) {
    Retry();
    return reinterpret_cast<decltype(&GetModuleHandleA)>(g_imports[1].original)(name);
}

void HookImports() {
    const auto base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    const auto nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!directory.VirtualAddress) return;
    void* const hooks[2] = {reinterpret_cast<void*>(StartupInfoHook), reinterpret_cast<void*>(ModuleHandleHook)};
    for (auto d = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + directory.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), "kernel32.dll") || !d->OriginalFirstThunk) continue;
        const auto names = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + d->OriginalFirstThunk);
        const auto places = reinterpret_cast<void**>(base + d->FirstThunk);
        for (int i = 0; names[i].u1.AddressOfData; ++i) {
            if (IMAGE_SNAP_BY_ORDINAL(names[i].u1.Ordinal)) continue;
            const auto name = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names[i].u1.AddressOfData)->Name;
            for (int k = 0; k < 2; ++k)
                if (!std::strcmp(name, g_imports[k].name)) {
                    g_imports[k].place = places + i;
                    g_imports[k].original = places[i];
                    SetImport(places + i, hooks[k]);
                }
        }
    }
}

bool IsGame() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    const wchar_t* name = wcsrchr(path, L'\\');
    return name && !_wcsicmp(name + 1, L"fforce.exe") && GetModuleHandleW(nullptr) == reinterpret_cast<HMODULE>(0x400000);
}

void ReadSettings(HMODULE self) {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || name + 16 >= path + MAX_PATH) return;
    wcscpy_s(name + 1, 16, L"ffcn.ini");
    g_wide = GetPrivateProfileIntW(L"Screen", L"Widescreen", 1, path) != 0;
}

// ---------------------------------------------------------------- DirectInput

FARPROC SystemFunction(const char* name) {
    static HMODULE library;
    if (!library) {
        wchar_t path[MAX_PATH + 16];
        const UINT n = GetSystemDirectoryW(path, MAX_PATH);
        if (!n || n >= MAX_PATH) return nullptr;
        wcscat_s(path, L"\\dinput.dll");
        library = LoadLibraryW(path);
    }
    return library ? GetProcAddress(library, name) : nullptr;
}

template <class Fn, class... Args>
HRESULT Pass(const char* name, Args... args) {
    const auto f = reinterpret_cast<Fn>(SystemFunction(name));
    return f ? f(args...) : E_FAIL;
}

}  // namespace

extern "C" {

HRESULT WINAPI ProxyCreateA(HINSTANCE i, DWORD v, void** out, IUnknown* outer) {
    return Pass<HRESULT(WINAPI*)(HINSTANCE, DWORD, void**, IUnknown*)>("DirectInputCreateA", i, v, out, outer);
}
HRESULT WINAPI ProxyCreateW(HINSTANCE i, DWORD v, void** out, IUnknown* outer) {
    return Pass<HRESULT(WINAPI*)(HINSTANCE, DWORD, void**, IUnknown*)>("DirectInputCreateW", i, v, out, outer);
}
HRESULT WINAPI ProxyCreateEx(HINSTANCE i, DWORD v, const IID* id, void** out, IUnknown* outer) {
    return Pass<HRESULT(WINAPI*)(HINSTANCE, DWORD, const IID*, void**, IUnknown*)>("DirectInputCreateEx", i, v, id, out, outer);
}
HRESULT WINAPI ProxyGetClassObject(const CLSID* c, const IID* i, void** out) {
    return Pass<HRESULT(WINAPI*)(const CLSID*, const IID*, void**)>("DllGetClassObject", c, i, out);
}
HRESULT WINAPI ProxyCanUnloadNow() { return S_FALSE; }

// For the tests: change the game image that is already in memory.
BOOL WINAPI FfcnApply() { return Apply(); }

}

BOOL WINAPI DllMain(HINSTANCE self, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(self);
        ReadSettings(self);
        if (IsGame() && !Apply()) HookImports();
    }
    return TRUE;
}
