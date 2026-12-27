// IJ2FrameLab - advanced frame meter: one richer cell per simulated frame, and runs of equal cells.
// Pure logic (no game or ImGui access) so it can be tested on the host: tests/framecells_test.cpp
#pragma once
#include <cstdint>
#include <vector>

namespace fc {

enum class Kind : uint8_t { None, Idle, Startup, Active, Recovery, HitStun, BlockStun, Down, GetUp, Busy, Cine };

enum : uint8_t {
    kMoveStart = 1,   // first frame of a move
    kChained = 2,     // ... that cut the previous move short (string follow-up / cancel)
    kContact = 4,     // this fighter's attack connected on this frame
};

struct Cell {
    Kind kind = Kind::None;
    uint8_t flags = 0;
    uint32_t frame = 0;   // the meter's logical frame number
};

// Knockdown bookkeeping between frames. phase: 0 none, 1 on the ground, 2 getting up.
struct Tracker {
    int phase = 0;
    int zeroRun = 0;   // frames of "free" flags seen since the fighter was on the ground
};

// base  : what the frame meter already decided (None / Idle / Startup / Active / Recovery / HitStun / BlockStun),
//         where HitStun also stands for "busy with something else".
// flags : the fighter's state flags (0 when unknown).
// rewriteBack: set to the number of cells just before this one that were recorded as Idle but turn out to be part
//         of the knockdown (the flags read 0 for a few frames between lying on the ground and getting up).
Kind Next(Tracker& t, Kind base, uint32_t flags, int& rewriteBack);

struct Run {
    int first = 0, count = 0;
    Kind kind = Kind::None;
    bool gap = false;   // free frames between two stuns: the defender could have acted
};
std::vector<Run> Runs(const Cell* cells, int n);

const char* Label(Kind k);

// Hit, block, knockdown, get-up on the first frames: the fighter cannot act. Walking, crouching, dashing, jumping have flags
// too, but not this bit; an attack of the fighter's own has both 0x4000 and 0x1000.
inline bool Reacting(uint32_t flags) { return (flags & 0x5000) == 0x4000; }
// Lying on the ground: 0x460D in every knockdown. The low four bits of the state flags are a number, so the hit reaction
// bits belong to the test: 0x200E is a neutral jump taking off.
inline bool OnGround(uint32_t flags) { return (flags & 0x440C) == 0x440C; }

}   // namespace fc
