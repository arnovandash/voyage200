// Voyage 200 keyboard matrix: 10 rows x 8 columns.
//
// Row r is selected when bit r of the row mask ($600018:1-0, $600019) is 0.
// $60001B returns one bit per column, 0 = a key in that column is down.
// Column i of TiEmu's keyRowV200 table (src/core/ti_hw/kbd.c) is bit 7-i.
#pragma once

#include <cctype>
#include <cstring>
#include <string>
#include <vector>

namespace v200 {

struct KeyPos { int row; int bit; };

struct KeyName { const char *name; int row; int bit; };

// Names follow the key caps. Row/bit from TiEmu keyRowV200.
inline constexpr KeyName KEYS[] = {
    // row 0
    {"DOWN", 0, 7}, {"RIGHT", 0, 6}, {"UP", 0, 5}, {"LEFT", 0, 4},
    {"HAND", 0, 3}, {"SHIFT", 0, 2}, {"DIAMOND", 0, 1}, {"2ND", 0, 0},
    // row 1
    {"3", 1, 7}, {"2", 1, 6}, {"1", 1, 5}, {"F8", 1, 4}, {"W", 1, 3}, {"S", 1, 2}, {"Z", 1, 1},
    // row 2
    {"6", 2, 7}, {"5", 2, 6}, {"4", 2, 5}, {"F3", 2, 4}, {"E", 2, 3}, {"D", 2, 2}, {"X", 2, 1},
    // row 3
    {"9", 3, 7}, {"8", 3, 6}, {"7", 3, 5}, {"F7", 3, 4}, {"R", 3, 3}, {"F", 3, 2}, {"C", 3, 1}, {"STO", 3, 0},
    // row 4
    {",", 4, 7}, {")", 4, 6}, {"(", 4, 5}, {"F2", 4, 4}, {"T", 4, 3}, {"G", 4, 2}, {"V", 4, 1}, {"SPACE", 4, 0},
    // row 5
    {"TAN", 5, 7}, {"COS", 5, 6}, {"SIN", 5, 5}, {"F6", 5, 4}, {"Y", 5, 3}, {"H", 5, 2}, {"B", 5, 1}, {"/", 5, 0},
    // row 6
    {"P", 6, 7}, {"ENTER2", 6, 6}, {"LN", 6, 5}, {"F1", 6, 4}, {"U", 6, 3}, {"J", 6, 2}, {"N", 6, 1}, {"^", 6, 0},
    // row 7
    {"*", 7, 7}, {"APPS", 7, 6}, {"CLEAR", 7, 5}, {"F5", 7, 4}, {"I", 7, 3}, {"K", 7, 2}, {"M", 7, 1}, {"=", 7, 0},
    // row 8
    {"ESC", 8, 6}, {"MODE", 8, 5}, {"+", 8, 4}, {"O", 8, 3}, {"L", 8, 2}, {"THETA", 8, 1}, {"BACKSPACE", 8, 0},
    // row 9
    {"(-)", 9, 7}, {".", 9, 6}, {"0", 9, 5}, {"F4", 9, 4}, {"Q", 9, 3}, {"A", 9, 2}, {"ENTER", 9, 1}, {"-", 9, 0},
};

inline bool findKey(const std::string &name, KeyPos &out)
{
    std::string up;
    for (char c : name) up += char(std::toupper(static_cast<unsigned char>(c)));
    if (up == "ESCAPE") up = "ESC";
    if (up == "DEL" || up == "BKSP") up = "BACKSPACE";
    if (up == "STORE") up = "STO";
    for (const auto &k : KEYS) {
        if (up == k.name) { out = {k.row, k.bit}; return true; }
    }
    return false;
}

// Key name(s) to type one character. Letters type lowercase on AMS; an
// uppercase letter is SHIFT + letter. Returns an empty list if unknown.
inline std::vector<std::string> keysForChar(char c)
{
    if (c >= 'a' && c <= 'z') return { std::string(1, char(c - 32)) };
    if (c >= 'A' && c <= 'Z') return { "SHIFT", std::string(1, c) };
    if (c >= '0' && c <= '9') return { std::string(1, c) };
    if (c == ' ') return { "SPACE" };
    if (c == '\n') return { "ENTER" };
    const char *direct = ",()/^*=+.-";
    if (std::strchr(direct, c)) return { std::string(1, c) };
    return {};
}

} // namespace v200
