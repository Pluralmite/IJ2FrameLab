// IJ2FrameLab - what the frame data displays show, and where the HUD style puts it.
// Pure logic (no game or ImGui access) so it can be tested on the host: tests/hudmodel_test.cpp
#pragma once
#include <string>
#include <vector>
#include "game.h"

namespace hudm {

// ---- place: the game's HUD is laid out on 1920x1080
struct Fit { float s = 1, ox = 0, oy = 0; };   // HUD units -> pixels: x * s + ox
Fit FitScreen(float sw, float sh);             // whole HUD visible and centred, whatever the screen's shape
extern const float kBarX[2][2];                // left and right end of each fighter's frame bar
float BarY(int player, float x);               // its top edge: follows the lower edge of the health bar

// ---- the timeline both fighters share
struct Timeline { int cells = 120; bool dense = false; int shown = 0; };   // cells: room on the bar; shown: cells recorded and drawn
Timeline TimelineFor(const PlayerMeter& a, const PlayerMeter& b);
bool Attacked(const PlayerMeter& m, int shown);   // a move of this fighter is on the timeline

// a name for the screen: notation ("B1,1,U3") as it is, the game's internal names in words ("BC_GimmickCanaryCry" -> "CANARY CRY")
std::string ScreenName(const std::string& name);

// ---- numbers (the ADVANCED table and the HUD style show the same)
enum class Tone : uint8_t { Plain, Live, Good, Bad, Dim };
enum Col { StartUp, Active, Recovery, Total, OnHit, OnBlock, Cancel, kCols };
struct Numbers {
    std::string v[kCols];             // measured
    Tone tone[kCols] = {};
    bool list = false;                // the move is in the move list:
    std::string l[kCols];             // its numbers
    bool differs = false;             // ... and the measured ones do not match them
};
MoveStats Shown(const PlayerMeter& m);   // the move in progress once it has been active, else the last finished one
Numbers NumbersFor(const PlayerMeter& m);

// ---- advantage of the exchange on the timeline
struct Lead { int row = -1, first = 0, count = 0; bool live = false; };   // frames on `row` during which the other fighter is already free
Lead LeadFor(const GameState& g, int shown);
struct Centre { bool show = false, live = false, blocked = false, kd = false; int value = 0; int first = -1; };   // value: from the attacker's side; first: who acts first (-1 = same frame)
Centre CentreFor(const GameState& g, int shown);

}   // namespace hudm
