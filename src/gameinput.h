// IJ2FrameLab - input as the game's own menus get it, for the mod's menus: every kind of pad and the keyboard, through the game's
// controller words, and the device used last, as the game itself knows it (that is what its button prompts follow).
#pragma once
#include "glyphs.h"
#include <cstdint>
#include <string>

namespace gin {

// the game's controller word (see recmix.h): directions 1 2 4 8, Y 10, A 20, X 40, B 80, START 100, BACK 200, clicks 400 800, LB 1000, RB 2000
constexpr uint32_t kY = 0x10, kA = 0x20, kX = 0x40, kB = 0x80, kStart = 0x100, kBack = 0x200, kLB = 0x1000, kRB = 0x2000, kLT = 0x4000, kRT = 0x8000;

bool Init(uintptr_t controllers);  // once; controllers: the game's 12 controller records. false = this game build is not recognised
bool Available();
const wchar_t* Trigger(bool right);        // the symbol of a trigger itself, for a text of the game: its own "[LTRIG]" is the button a player has put flip stance on
void GameThread();                 // once per tick, after the game has read the devices and before it uses what it read
void Shutdown();                   // nothing is held back any more

uint32_t Held();                   // what is held on any device
constexpr int kDevices = 8;        // 0-7 real ones, 8-11 virtual
void Words(uint32_t (&w)[kDevices]);   // game thread: each device's word as the game reads it in this tick
void MuteUp();                     // game thread: up is not for the game until it has been let go
// The mod's own menu owns the input: the game sees every device let go, and after it closes each one stays quiet until it is let go.
void SetCapture(bool on);
void SetMenuKeys(bool on);        // a menu of ours is open: the keyboard means what it means in the game's menus (Enter, Esc, W), not in the fight
void SetFightKeys(bool on);       // the other way round, where the game is with the menus: a fighter of a replay is his now
uint32_t KeyTriggers();            // kLT, kRT: their keys are held while the keyboard goes with the menus, where the game has none for them

glyph::Family Current();           // the device used last
std::string Label(glyph::Button b);   // its name on that device: "A", "CROSS", "Enter"
int Changes();                     // goes up whenever one of these answers changes

}
