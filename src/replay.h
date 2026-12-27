// IJ2FrameLab - replay takeover: while a match replay runs, the user steps in as either fighter, tries the moment again as often as he
// wants, and gives control back. Only ever acts while the game itself plays a replay back; a live match never has that.
//
// How: the game's own rollback saves the moment, and the replay goes on feeding what both players pressed; only the chosen fighter gets the
// user's presses instead. Going back restores that save and the place in the replay file. The rules are in replaymodel.h.
#pragma once
#include "replaymodel.h"
#include <cstdint>
#include <string>

namespace rp {

bool InstallHooks();                       // after ql::InstallHooks (scripts); false = this game build is not recognised
bool Available();
void Shutdown();                           // gives control back first
bool Playing();                            // the game plays a replay back (any thread)
bool Taken();
bool MatchDecided();                       // the match of any mode is over, its end is being shown

// ---- the replay's pause menu (game thread)
bool Row(uint32_t function);               // a row was started; true = it was ours and is taken care of
const wchar_t* OnTextKey(const char* key); // text of our rows, nullptr = not ours

void PressKey(int player);                 // F9 = 1, F10 = 2: the stick clicks of a keyboard (render thread)
void Command(const std::string& args);     // test scripts

struct View {
    takem::State state = takem::State::Off;
    takem::Why why = takem::Why::None;
    int player = 0;                        // 1, 2: whom he controls
    int tries = 0;
    float countLeft = 0;                   // 1 .. 0
    float seconds = 0;                     // left in this try
    int leaving = 0;                       // back at the end of the cutscene: 1 to try again, 2 to give control back
    bool waiting = false;                  // he takes over as soon as the cutscene is over (state: Watch)
    std::string who;                       // "BLACK CANARY"
    std::string retryKey, giveKey;         // "BACK", "L3"
    int scrub = 0;                         // -1 the fight runs backwards, 1 fast forward
    int speed = 1;                         // 2, 4, 8; 1 in a cutscene
    bool scrubWaits = false;               // it goes back as soon as the cutscene is over
    enum class Edge { None, Start, Stage, Memory } edge = Edge::None;   // it goes back no further: the start of the fight, a change of the stage, all that is kept
    float time = 0;                        // seconds since the fight began
    float part = 1;                        // of what he has seen, 0 .. 1
};
View GetView();                            // render thread

}
