// IJ2FrameLab - the box in the fight while the dummy is recorded or plays at random (their menu is in the game's AI OPTIONS, aioptions.h).
// Drawing only (ImGui, no game), so tools/hud_render.cpp can draw it on the host.
#pragma once
#include "dummyrec.h"
#include "hudframe.h"

namespace recui {

void DrawBox(ImDrawList* dl, float sw, float sh, const drec::View& v, const hudf::Fonts& fonts);

}   // namespace recui
