// IJ2FrameLab - RESET SHORTCUTS: where RESET and a direction put the fighters (host-tested, tests/resetmodel_test.cpp).
#pragma once
#include <cstdint>

namespace resetm {

// RESET POSITION and P1 POSITION of PRACTICE OPTIONS, in the game's numbers
enum Position { Centre = 0, LeftEnd = 1, RightEnd = 2, InPlace = 3, Saved = 4, UpdateSaved = 5 };
struct Spot { int position = Centre; int p1Right = 0; };
inline bool operator==(const Spot& a, const Spot& b) { return a.position == b.position && a.p1Right == b.p1Right; }

// the directions of the device RESET was pressed on. words: what each device holds now
uint32_t Held(const uint32_t* words, int count);

// held: a controller word. Left and right win over up and down; without a direction the last spot stays
Spot Next(Spot now, uint32_t held);
// the word with up let go, everything else as it is: P1 is not to jump because up is still held after a swap
uint32_t WithoutUp(uint32_t w);
// the options that only the greyed rows could change again
Spot Usable(Spot s);

}
