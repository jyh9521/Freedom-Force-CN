// dinput.dll beside fforce.exe: passes DirectInput on to Windows, and teaches the game to show Chinese text,
// to caption its films, to use the real proportions of the screen and to handle the mouse as Windows does.
//
// Every place in the game that is changed is compared with the expected bytes first. When one of them
// differs, nothing at all is changed.
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "font_table.h"
#include "layout.h"
#include "subtitle_table.h"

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
using CopyFn = Text*(__thiscall*)(Text*, const Text*, int, int);
using UpdateFn = void(__thiscall*)(void*);
using MessageFn = void(__cdecl*)(const Text*);
using LanguageFn = void(__thiscall*)(void*, const char*);
using CurrentFn = Text*(__cdecl*)(Text*);
using CvarFn = float(__thiscall*)(void*, const char*);
using SizeFn = int(__thiscall*)(void*);

const auto GameInit = reinterpret_cast<InitFn>(0x569004);
const auto GameQuad = reinterpret_cast<QuadFn>(0x56947D);
const auto GameErase = reinterpret_cast<EraseFn>(0x401320);
const auto GameAssign = reinterpret_cast<AssignFn>(0x4015F7);
const auto GameCopy = reinterpret_cast<CopyFn>(0x4013BC);
const auto GameUpdateLabel = reinterpret_cast<UpdateFn>(0x519DEF);
const auto GameMessage = reinterpret_cast<MessageFn>(0x516AB9);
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

// The camera hangs 300 units above the ground and the player moves it away by up to CAM_MAX_ZOOM more, 200 in
// the game. Cut scenes set their distance without this limit. A mission that asks for less than 200 gets it.
constexpr float FARTHEST = 200;
int g_zoom = 500;  // 0 keeps the limit of the game

float __fastcall CameraFarthest(void* cvar, void*, const char* name) {
    const float limit = GameCvar(cvar, name);
    return limit >= FARTHEST && limit < static_cast<float>(g_zoom) ? static_cast<float>(g_zoom) : limit;
}

// The limit of a mission would stay for all missions after it, so a new camera begins with that of the game.
void __fastcall StartCamera(void* camera) {
    constexpr char NAME[] = "CAM_MAX_ZOOM";
    void* const cvars = reinterpret_cast<void*(__cdecl*)()>(0x4024D2)();
    if (g_zoom && GameCvar(cvars, NAME) < FARTHEST)
        reinterpret_cast<void(__thiscall*)(void*, const char*, float)>(0x40B5B0)(cvars, NAME, FARTHEST);
    reinterpret_cast<void(__thiscall*)(void*)>(0x4BF57C)(camera);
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

const char* ShownName(const char* text);

// CFont::getWidth
float __fastcall Measure(const Font* font, void*, const char* text) {
    const Sheet* sheet = SheetOf(font);
    if (const char* shown = sheet ? ShownName(text) : nullptr) text = shown;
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

// Three names are written in the program and also identify things there, so only what is shown changes.
struct Name { const char *english, *chinese; };
const Name NAMES[] = {
    {"campaign mission", "\xD5\xBD\xD2\xDB\xC8\xCE\xCE\xF1"},          // 战役任务
    {"dangerroom", "\xCE\xA3\xCF\xD5\xD1\xB5\xC1\xB7\xCA\xD2"},        // 危险训练室
    {"player 1", "\xCD\xE6\xBC\xD2 1"},                                // 玩家 1
};

const char* ShownName(const char* text) {
    if (text)
        for (const auto& n : NAMES)
            if (!_stricmp(text, n.english)) return n.chinese;
    return nullptr;
}

// The update of a label of one line. The label keeps its own text.
void __fastcall UpdateLabel(BYTE* label, void*) {
    auto& text = *reinterpret_cast<Text*>(label + 0x68);
    const Text own = text;
    if (const char* shown = ShownName(own.data)) {
        text.data = const_cast<char*>(shown);
        text.length = static_cast<int>(std::strlen(shown));
    }
    GameUpdateLabel(label);
    text = own;
}

// The text that is about to be broken into lines, in a copy that belongs to the game's own function.
Text* __fastcall CopyBoxText(Text* copy, void*, const Text* text, int from, int count) {
    GameCopy(copy, text, from, count);
    if (const char* shown = ShownName(copy->data)) GameAssign(copy, shown, static_cast<int>(std::strlen(shown)));
    return copy;
}

const char DISTANCE[] = "%d \xC3\xD7";  // metres

// ---------------------------------------------------------------- captions of the films

bool g_captions = true;

// The game can show captions at times that are stored in a film, but the English films store none. They
// come from the table of this plug-in instead. `film` is the object that plays and `path` its file; the
// result is the value of the game's own option.
float __cdecl FilmCaptions(BYTE* film, const char* path) {
    if (!g_captions || !path) return 0;
    // Art/library/cut_scenes/<name>/scene.nif
    for (const char* p = path; *p;) {
        const size_t length = std::strcspn(p, "/\\");
        for (const auto& f : FILMS)
            if (std::strlen(f.name) == length && !_strnicmp(f.name, p, length)) {
                *reinterpret_cast<const FilmCaption**>(film + 0xD4) = f.captions;
                *reinterpret_cast<int*>(film + 0xD8) = f.count;
                return 1;
            }
        p += length;
        if (*p) ++p;
    }
    return 0;
}

__declspec(naked) void FilmThunk() {
    __asm {
        push dword ptr [ebp + 0xC]
        push esi
        call FilmCaptions
        add esp, 8
        ret 4
    }
}

// The game looks for the place of the captions only once, which may be before that place exists.
void __cdecl ShowCaption(const Text* text) {
    static const DWORD CACHES[2][2] = {{0x72204C, 0x722050}, {0x72202C, 0x722030}};
    for (const auto& c : CACHES)
        if (!*reinterpret_cast<void**>(static_cast<uintptr_t>(c[0]))) *reinterpret_cast<BYTE*>(static_cast<uintptr_t>(c[1])) &= ~1;
    GameMessage(text);
}

// ---------------------------------------------------------------- mouse

constexpr float COUNT = 0.002f;  // part of the screen that one count of the mouse is worth in the game
int g_speed = 100;               // percent; 0 keeps the speed of the game

struct Pointer { float x, y; };

// Part of the screen for one count of the mouse, so that the pointer goes as far as it does on the desktop.
const Pointer& PointerSpeed() {
    static Pointer speed;
    if (speed.x) return speed;
    speed = {COUNT, COUNT};
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    if (g_speed <= 0 || !EnumDisplaySettingsW(nullptr, ENUM_REGISTRY_SETTINGS, &mode) || mode.dmPelsWidth < 320 || mode.dmPelsHeight < 200)
        return speed;
    int step = 10;
    SystemParametersInfoW(SPI_GETMOUSESPEED, 0, &step, 0);
    const float factor = layout::PointerFactor(step) * static_cast<float>(g_speed) / 100;
    speed = {factor / static_cast<float>(mode.dmPelsWidth), factor / static_cast<float>(mode.dmPelsHeight)};
    return speed;
}

float __stdcall MoveX(int counts) { return static_cast<float>(counts) * PointerSpeed().x; }
float __stdcall MoveY(int counts) { return static_cast<float>(counts) * PointerSpeed().y; }

// The camera turns by the counts of the mouse. It keeps the angle it had for a way of the pointer.
float __fastcall OrbitSpeed(void* cvar, void*, const char* name) {
    return GameCvar(cvar, name) * PointerSpeed().x / COUNT;
}

// Is a key pressed? `key` in ecx, the state of the keyboard in edx, eax 0. An action without a key has the
// number -1. The game reads the byte before the keys for it, and then the camera moves on its own.
__declspec(naked) void KeyState() {
    __asm {
        test ecx, ecx
        js none
        cmp [edx + ecx + 0xC], al
        setne al
    none:
        ret
    }
}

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
    {0x6B0300, Kind::Address, 0x519DEF, P(UpdateLabel)},
    {0x51BE18, Kind::Call, 0x4013BC, P(CopyBoxText)},
    {0x50C8C5, Kind::Call, 0x40AEC0, P(FilmThunk)},
    {0x50CC51, Kind::Call, 0x516AB9, P(ShowCaption)},
    {0x4C63C4, Kind::Call, 0x40AEC0, P(OrbitSpeed)},
    {0x4BE146, Kind::Call, 0x40AEC0, P(CameraFov)},
    {0x4BE15A, Kind::Call, 0x40AEC0, P(CameraAspect)},
    {0x4BF5DB, Kind::Call, 0x40AEC0, P(CameraFarthest)},
    {0x4BE04F, Kind::Call, 0x4BF57C, P(StartCamera)},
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

// The counts of the mouse become a way on the screen: mov [ebp-C], eax / fild / fmul [edi+C] / fstp [ebp+n]
struct Way {
    DWORD at;
    BYTE place;  // n
    const void* value;
};
const Way WAYS[] = {{0x569DAD, 0xC8, P(MoveX)}, {0x569DBE, 0xF8, P(MoveY)}};
const BYTE WAY_HEAD[11] = {0x89, 0x45, 0xF4, 0xDB, 0x45, 0xF4, 0xD8, 0x4F, 0x0C, 0xD9, 0x5D};

// cmp [edx+ecx+C], al / setne al, or the jump of the mouse fix that some players have already
constexpr DWORD KEYS_AT = 0x56DF00;
const BYTE KEYS_OLD[7] = {0x38, 0x44, 0x0A, 0x0C, 0x0F, 0x95, 0xC0};
const BYTE KEYS_FIXED[7] = {0xE9, 0x8D, 0xE5, 0x02, 0x00, 0x90, 0x90};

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
    for (const auto& w : WAYS) {
        const auto p = reinterpret_cast<const BYTE*>(static_cast<uintptr_t>(w.at));
        if (std::memcmp(p, WAY_HEAD, sizeof WAY_HEAD) || p[11] != w.place) return false;
    }
    const auto keys = reinterpret_cast<const void*>(KEYS_AT);
    return !std::memcmp(keys, KEYS_OLD, 7) || !std::memcmp(keys, KEYS_FIXED, 7);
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
    constexpr DWORD FROM = 0x401000, SIZE = 0x2A8000, TABLES = 0x6B0000, TABLES_SIZE = 0x1000;
    DWORD old, oldTables;
    if (!VirtualProtect(reinterpret_cast<void*>(FROM), SIZE, PAGE_EXECUTE_READWRITE, &old)) return false;
    if (!VirtualProtect(reinterpret_cast<void*>(TABLES), TABLES_SIZE, PAGE_READWRITE, &oldTables)) {
        VirtualProtect(reinterpret_cast<void*>(FROM), SIZE, old, &old);
        return false;
    }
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
    for (const auto& w : WAYS) {  // push eax / call / fstp [ebp+n] / nop
        const auto p = reinterpret_cast<BYTE*>(static_cast<uintptr_t>(w.at));
        const DWORD way = static_cast<DWORD>(reinterpret_cast<uintptr_t>(w.value)) - (w.at + 6);
        p[0] = 0x50;
        p[1] = 0xE8;
        std::memcpy(p + 2, &way, 4);
        p[6] = 0xD9;
        p[7] = 0x5D;
        p[8] = w.place;
        std::memset(p + 9, 0x90, 3);
    }
    if (const auto p = reinterpret_cast<BYTE*>(KEYS_AT); !std::memcmp(p, KEYS_OLD, 7)) {
        const DWORD way = static_cast<DWORD>(reinterpret_cast<uintptr_t>(P(KeyState))) - (KEYS_AT + 5);
        p[0] = 0xE9;
        std::memcpy(p + 1, &way, 4);
        p[5] = p[6] = 0x90;
    }
    VirtualProtect(reinterpret_cast<void*>(TABLES), TABLES_SIZE, oldTables, &oldTables);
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

const char DONE[] = "changes: made\r\n", WAITING[] = "changes: not made, waiting for the program to be unpacked\r\n";

void WriteLog(const char* line);

void Retry() {
    if (g_done || !Apply()) return;
    WriteLog(DONE);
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

wchar_t g_log[MAX_PATH];

// One line beside the game that tells whether the changes were made. It helps when a player reports a fault.
void WriteLog(const char* line) {
    if (!*g_log) return;
    const HANDLE f = CreateFileW(g_log, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n;
    WriteFile(f, line, static_cast<DWORD>(std::strlen(line)), &n, nullptr);
    CloseHandle(f);
}

void ReadSettings(HMODULE self) {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(self, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    wchar_t* name = wcsrchr(path, L'\\');
    if (!name || name + 16 >= path + MAX_PATH) return;
    wcscpy_s(name + 1, 16, L"ffcn.ini");
    g_wide = GetPrivateProfileIntW(L"Screen", L"Widescreen", 1, path) != 0;
    g_captions = GetPrivateProfileIntW(L"Subtitles", L"Show", 1, path) != 0;
    g_speed = static_cast<int>(GetPrivateProfileIntW(L"Mouse", L"Speed", 100, path));
    if (g_speed > 1000) g_speed = 1000;
    g_zoom = static_cast<int>(GetPrivateProfileIntW(L"Camera", L"MaxZoom", 500, path));
    if (g_zoom < 0) g_zoom = 0;
    if (g_zoom > 2000) g_zoom = 2000;  // the game draws nothing beyond 5000
    if (IsGame()) {
        wcscpy_s(g_log, path);
        wcscpy_s(wcsrchr(g_log, L'\\') + 1, 16, L"ffcn.log");
    }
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
        if (IsGame()) {
            const bool done = Apply();
            WriteLog(done ? DONE : WAITING);
            if (!done) HookImports();
        }
    }
    return TRUE;
}
