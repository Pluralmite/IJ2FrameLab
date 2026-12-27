// IJ2FrameLab - the box in the fight while the dummy is recorded or plays at random (their menu is in the game's AI OPTIONS, aioptions.h),
// and the one of a replay takeover.
// Drawing only (ImGui, no game), so tools/hud_render.cpp can draw it on the host.
#pragma once
#include "dummyrec.h"
#include "hudframe.h"
#include "replay.h"

namespace recui {

void DrawBox(ImDrawList* dl, float sw, float sh, const drec::View& v, const hudf::Fonts& fonts);
void DrawTakeover(ImDrawList* dl, float sw, float sh, const rp::View& v, const hudf::Fonts& fonts);   // a fighter of a match replay is taken over

}   // namespace recui
