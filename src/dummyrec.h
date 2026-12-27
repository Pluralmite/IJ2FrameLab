// IJ2FrameLab - dummy recordings with random playback (offline practice only).
//
// Up to six recordings per dummy character. One button of the pad records into the next empty slot, another plays the
// recordings at random, both during the fight. While one is recorded the user's controller moves the dummy; when one is
// played the dummy is handed to a controller record of ours, the way the game's own ENEMY TYPE: PLAYBACK does it, and gets
// its AI back afterwards. The logic without the game is in recmix.*; this is the game side and the storage; recui.* draws it.
#pragma once
#include "recmix.h"
#include <string>

struct PlayerMeter;

namespace drec {

bool InstallHooks();             // once, after MinHook is initialised; false = this game build is not recognised
bool Available();
// render thread, every frame: in an offline practice fight?, both fighters' character asset names, and their frame meters
// with the number of the last frame on them (what a recording does is named from there)
void Tick(bool offlinePractice, const std::string& p1, const std::string& p2, const PlayerMeter meters[2], uint64_t meterFrame);
void Shutdown();                 // gives the dummy its AI and block mode back; call before the hooks are removed

// ---- options (AI OPTIONS, see aioptions.h)
enum class Show { Afterwards, RightAway, Never };                                     // which recording random playback picked
enum class Btn { L3, R3, RsUp, RsDown, RsLeft, RsRight, Off, Count };                 // for RECORD and for PLAY / STOP
struct Options {
    rmix::When when = rmix::When::Loop;
    rmix::Gap gap = rmix::Gap::Random;
    Show show = Show::Afterwards;
    bool reset = false;          // the positions are reset after each recording random playback played
    Btn rec = Btn::L3, play = Btn::R3;
};
Options GetOptions();
void SetOptions(const Options& o);

struct Slot { bool filled = false, mix = true; rmix::Chance chance = rmix::Chance::Normal; float seconds = 0; std::string what; };
Slot GetSlot(int slot);
std::string DummyName();         // "SUPERMAN"
void SetMix(int slot, bool on);
void SetChance(int slot, rmix::Chance c);
void Delete(int slot);
// both leave the pause menu by themselves
void Record(int slot);
void Play(int slot);

// ---- the two buttons (also F9 / F10; fromMenu: leave the pause menu for it)
void PressRecord(bool fromMenu = false);
void PressPlay(bool fromMenu = false);
bool RandomOn();
bool EnemyTypeOk();              // false while the game's own RECORD / PLAYBACK has the dummy
int EnemyTypeNow();             // ENEMY TYPE: 0 custom, 1 AI, 2 human, 3 record, 4 playback
void KeepAfterLoad(int type, bool random);   // game thread, when a fight loaded from the pause menu begins
void SetRandom(bool on);         // starts / ends random playback from a menu

// ---- what to show in the fight
struct View {
    enum class Kind { None, Armed, Recording, Saved, Random, Note } kind = Kind::None;
    int slot = 0;                // Armed, Recording, Saved
    float seconds = 0;
    std::string lead, text;      // Saved: text = what it does; Random: the line under the slots; Note: text = the message
    bool filled[rmix::kSlots] = {}, play[rmix::kSlots] = {};
    int lit = -1;                // Random: the slot that played (or plays, SHOW WHAT PLAYED = RIGHT AWAY)
    std::string who, recKey, playKey;
};
View GetView();

// bot command "drec ..." (tests only)
void Command(const std::string& args);

}
