// IJ2FrameLab - draws a button of the device in use: Xbox letters, PlayStation shapes, keyboard keys (ImGui only, host-renderable).
#pragma once
#include "glyphs.h"
#include "imgui.h"

namespace padicons {

// p: left end and middle of the line the text beside it stands in; h: its height. label: the key's name (keyboard only)
float Width(ImFont* f, float h, glyph::Family fam, glyph::Button b, const std::string& label);
void Draw(ImDrawList* dl, ImFont* f, ImVec2 p, float h, glyph::Family fam, glyph::Button b, const std::string& label);

}
