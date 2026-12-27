// IJ2FrameLab - see glyphs.h
#include "glyphs.h"
#include <cstdlib>

namespace glyph {

static bool Has(const std::string& s, const char* t) { return s.find(t) != std::string::npos; }

Family FamilyOf(const std::string& t) {
    if (Has(t, "[vk") || Has(t, "[Mouse") || Has(t, "[mouse")) return Family::Keyboard;
    for (const char* p : {"PS4_", "[FP]", "[BP]", "[FK]", "[BK]"}) if (Has(t, p)) return Family::PlayStation;
    return Family::Xbox;
}

int KeyCode(const std::string& t) {
    const size_t i = t.find("[vk");
    if (i == std::string::npos || i + 5 > t.size()) return 0;
    const std::string hex = t.substr(i + 3, 2);
    return hex.find_first_not_of("0123456789ABCDEFabcdef") != std::string::npos ? 0 : (int)strtol(hex.c_str(), nullptr, 16);
}
std::string KeyLabel(const std::string& t) {   // spelled as on the game's own key symbols
    const int vk = KeyCode(t);
    if (!vk) return "";
    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) return std::string(1, (char)vk);
    if (vk >= 0x60 && vk <= 0x69) return "Num " + std::to_string(vk - 0x60);
    if (vk >= 0x70 && vk <= 0x87) return "F" + std::to_string(vk - 0x6F);
    static const struct { int vk; const char* n; } k[] = {
        {0x08, "Backspace"}, {0x09, "Tab"}, {0x0D, "Enter"}, {0x10, "Shift"}, {0xA0, "Shift"}, {0xA1, "Shift"}, {0x11, "Ctrl"}, {0xA2, "Ctrl"}, {0xA3, "Ctrl"},
        {0x12, "Alt"}, {0xA4, "Alt"}, {0xA5, "Alt"}, {0x13, "Pause"}, {0x14, "Caps"}, {0x1B, "Esc"}, {0x20, "Space"}, {0x21, "Pg Up"}, {0x22, "Pg Dn"}, {0x23, "End"},
        {0x24, "Home"}, {0x25, "Left"}, {0x26, "Up"}, {0x27, "Right"}, {0x28, "Down"}, {0x2D, "Ins"}, {0x2E, "Del"}, {0x6A, "Num *"}, {0x6B, "Num +"}, {0x6D, "Num -"},
        {0x6E, "Num ."}, {0x6F, "Num /"}, {0xBA, ";"}, {0xBB, "="}, {0xBC, ","}, {0xBD, "-"}, {0xBE, "."}, {0xBF, "/"}, {0xC0, "`"}, {0xDB, "["}, {0xDC, "\\"}, {0xDD, "]"}, {0xDE, "'"}};
    for (auto& e : k) if (e.vk == vk) return e.n;
    return "";
}

std::string PadLabel(Family f, Button b) {
    static const char* const xbox[] = {"A", "B", "X", "Y", "LB", "RB", "L3", "R3", "BACK"};
    static const char* const ps[] = {"CROSS", "CIRCLE", "SQUARE", "TRIANGLE", "L1", "R1", "L3", "R3", "TOUCHPAD"};
    return b < Button::Count ? (f == Family::PlayStation ? ps : xbox)[(int)b] : "";
}

}
