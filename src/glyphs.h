// IJ2FrameLab - button symbols for Xbox pads, PlayStation pads and the keyboard (host-tested, tests/glyphs_test.cpp).
// The game translates its "[A]" for the device used last: "[X360_FK]" (Xbox), "[FK]" (PlayStation), "[vk0D_INT]" (a key).
#pragma once
#include <string>

namespace glyph {

enum class Family { Xbox, PlayStation, Keyboard };
enum class Button { A, B, X, Y, LB, RB, L3, R3, Back, Count };

Family FamilyOf(const std::string& token);          // from the game's translation of "[A]"
int KeyCode(const std::string& token);              // "[vk0D_INT]" -> 0x0D; 0 when it is not a key
std::string KeyLabel(const std::string& token);     // "[vk0D_INT]" -> "Enter"; empty when it is not a key
std::string PadLabel(Family f, Button b);           // "RB" / "R1"; the face buttons of a PlayStation pad are CROSS, CIRCLE, SQUARE, TRIANGLE

}
