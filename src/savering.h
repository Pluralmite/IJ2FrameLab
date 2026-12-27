// IJ2FrameLab - the game's own list of saves (its rollback keeps the last 9 frames of a fight), made longer while a replay is watched.
// All of it on the game thread, between two frames.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
#include "places.h"

namespace ring {

constexpr int kRoom = 8192;                // saves: nine minutes at one every four frames; a save without its data is 0xE8 bytes

bool Init(uintptr_t save);                 // the game's save function; false = not as expected, the list stays as it is
bool Grow(uint8_t* saver);                 // our longer list, with what was in the game's
void Shrink(uint8_t* saver);               // the game's own again, with the newest of ours; the rest goes the way the game lets an old save go
bool Grown();
int Count(const uint8_t* saver);
int Room(const uint8_t* saver);
void Drop(uint8_t* saver, int keep);       // only the newest `keep` stay
void FreeData(uint8_t* saver, int i);      // of the i-th newest: it can be stepped over, but not gone back to

// With many saves the game's places for objects run out: see places.h.
bool HookPlaces(uintptr_t saverAt);        // the hooks are made, not switched on
void Close();                              // when the mod goes: nothing is lent any more
void Saved();                              // after each save while the list is ours
int FreePlaces();                          // that a new object can have now
const places::Book& Book();

}
