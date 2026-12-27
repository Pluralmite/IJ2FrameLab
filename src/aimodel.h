// IJ2FrameLab - the dummy recordings as rows of the game's AI OPTIONS: values and texts (host-tested, tests/glyphs_test.cpp).
#pragma once
#include "recmix.h"
#include <string>

namespace aim {

constexpr int kGameRows = 15, kRows = 18;                  // the game's rows; with ours under them
enum Main { kRandom = kGameRows, kPause, kEdit };          // our rows in AI OPTIONS
enum List { kReset, kSlot1, kShow = kSlot1 + rmix::kSlots, kRecBtn, kPlayBtn, kListRows };   // the slot list on the same panel

struct Mode { bool on = false; rmix::When when = rmix::When::Loop; };   // RANDOM RECORDINGS; off remembers the last mode
Mode NextMode(Mode m, int dir);
const char* ModeText(Mode m);
inline bool PauseUsed(Mode m) { return m.on && m.when == rmix::When::Loop; }
const char* GapText(rmix::Gap g);

void NextSlot(bool& mix, rmix::Chance& c, int dir);        // OFF, RARE, NORMAL, OFTEN
const char* SlotText(bool filled, bool mix, rmix::Chance c);
std::string SlotName(int slot, const std::string& what);

}
