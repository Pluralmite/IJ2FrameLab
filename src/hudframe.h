// IJ2FrameLab - PANEL STYLE = HUD: the frame data drawn on the lines of the game's own fight HUD.
// Needs only ImGui and hudmodel, so tools/hud_render.cpp can draw it on the host over a screenshot.
#pragma once
#include <string>
#include "imgui.h"
#include "game.h"

namespace hudf {

struct Fonts { ImFont* f[4] = {}; };   // the same typeface baked at growing sizes; missing ones are skipped
struct Names { std::string move, type; };   // of the move whose numbers show: notation, High / Mid / Low ...

ImU32 KindColor(fc::Kind k);
void Draw(ImDrawList* dl, float sw, float sh, const GameState& g, const Names names[2], const Fonts& fonts, bool frozen, bool clock = false);   // clock: the match clock runs (a replay), the advantage goes below it
void DrawLegendList(ImDrawList* dl, float sw, float sh, const Fonts& fonts);   // beside the FRAME LAB options

}   // namespace hudf
