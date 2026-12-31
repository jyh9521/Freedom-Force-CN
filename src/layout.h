// Text rules shared by the plug-in and its tests. Chinese text is GB2312: two bytes, both 0xA1 or higher.
#pragma once
#include <cstddef>

namespace layout {

inline bool High(char c) { return static_cast<unsigned char>(c) >= 0xA1; }

enum class Part { Single, Lead, Trail, Orphan };

// Tell what the byte at `at` is. Characters are paired from the start of the run of high bytes.
inline Part PartOf(const char* start, const char* at, const char* end) {
    if (!High(*at)) return Part::Single;
    size_t before = 0;
    for (const char* p = at; p > start && High(p[-1]); --p) ++before;
    if (before & 1) return Part::Trail;
    return at + 1 < end && High(at[1]) ? Part::Lead : Part::Orphan;
}

inline unsigned CodeAt(const char* p) {
    return static_cast<unsigned>(static_cast<unsigned char>(p[0])) << 8 | static_cast<unsigned char>(p[1]);
}

// Characters that must not begin a line.
inline bool Closing(unsigned code) {
    switch (code) {
    case 0xA3AC: case 0xA1A3: case 0xA1A2: case 0xA3BB: case 0xA3BA: case 0xA3BF: case 0xA3A1:  // ，。、；：？！
    case 0xA3A9: case 0xA1B7: case 0xA1B5: case 0xA1B1: case 0xA1AF: case 0xA1BF: case 0xA1B9: case 0xA1BB:  // ）》〉”’】」』
    case 0xA1AA: case 0xA1AD: case 0xA1A4: case 0xA3A5:  // — … · ％
        return true;
    default:
        return false;
    }
}

// Characters that must not end a line.
inline bool Opening(unsigned code) {
    switch (code) {
    case 0xA3A8: case 0xA1B6: case 0xA1B4: case 0xA1B0: case 0xA1AE: case 0xA1BE: case 0xA1B8: case 0xA1BA:  // （《〈“‘【「『
        return true;
    default:
        return false;
    }
}

inline bool ClosingAscii(char c) {
    switch (c) {
    case '!': case '%': case ')': case ',': case '.': case ':': case ';': case '?': case ']': case '}': case '"': case '\'':
        return true;
    default:
        return false;
    }
}

// A long text does not leave fewer characters than this on its last line; a short one is broken as before.
constexpr int kLastLine = 4, kLongText = 16;

// Tell whether a break at `at` would leave only a few characters for the last line of the paragraph.
inline bool NearEnd(const char* text, int length, int at) {
    while (length > at && (text[length - 1] == ' ' || text[length - 1] == '\r' || text[length - 1] == '\n' || !text[length - 1])) --length;
    int left = 0;
    for (int i = at; i < length && text[i] != '\r';) {
        if (!High(text[i]) || i + 1 >= length || !High(text[i + 1])) return false;  // Latin text keeps its own breaks
        const unsigned code = CodeAt(text + i);
        if (!Closing(code) && !Opening(code) && ++left >= kLastLine) return false;
        i += 2;
    }
    int before = 0;
    for (int i = at; i > 0 && text[i - 1] != '\r'; i -= High(text[i - 1]) ? 2 : 1) ++before;
    return before + left >= kLongText;
}

// Return the index of the last byte of the piece that starts at `from` and stays on one line. The result
// is -1 when the piece runs to the end of the text, and `length` when a line end comes first. A piece of Latin text ends with its blank, as in the original game.
inline int PieceEnd(const char* text, int length, int from) {
    int i = from;
    if (i >= length) return -1;
    for (;;) {
        bool open = false;
        if (High(text[i]) && i + 1 < length && High(text[i + 1])) {
            open = Opening(CodeAt(text + i));
            i += 2;
        } else if (High(text[i])) {
            i += 1;
        } else {
            if (text[i] == ' ') return i;
            if (text[i] == '\r') return length;  // behind the line end, which the caller finds on its own
            open = text[i] == '(' || text[i] == '[';
            i += 1;
            if (i < length && !High(text[i])) continue;  // the word goes on
        }
        if (i >= length) return -1;
        if (open) continue;
        if (text[i] == ' ') return i;
        if (High(text[i]) && i + 1 < length && High(text[i + 1])) {
            if (Closing(CodeAt(text + i))) continue;
        } else if (ClosingAscii(text[i])) {
            continue;
        }
        if (NearEnd(text, length, i)) continue;
        return i - 1;
    }
}

// How far Windows moves the pointer for one count of the mouse, by the pointer speed in its settings (1 to 20).
inline float PointerFactor(int step) {
    if (step < 1) step = 1;
    if (step > 20) step = 20;
    if (step <= 2) return step / 32.0f;
    return step <= 10 ? (step - 2) / 8.0f : 1 + (step - 10) / 4.0f;
}

}  // namespace layout
