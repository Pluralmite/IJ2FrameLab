// IJ2FrameLab - load the practice fight again with other characters or another stage, without the select screen (offline practice only).
//
// From the pause menu: the menu's script is sent the way it takes to leave a fight, and at the point where it would start the next mode the match is
// set up as the select screen does it at its end (PlayerSelect.mko: SetupPlayersAndBackground) and the practice mode is started again.
#pragma once
#include <string>

namespace ql {

struct Request { std::string p1, p2, stage; };   // "CHAR_Aquaman_MSTR", "BGND_Atlantis"; empty = stays

bool InstallHooks();           // once, after MinHook is initialised; false = this game build is not recognised
bool Available();
void Shutdown();
void Tick(bool offlinePractice, bool paused);    // render thread, every frame
void GameThread();             // game thread, once per tick

bool Start(const Request& r);  // the pause menu must be open; the load begins within a frame or two
bool Busy();                   // between Start and the new fight

std::string CharName(int player);   // of the fight that runs, in the game's spelling: "char_aquaman_mstr"
std::string StageName();            // "bgnd_atlantis"

// ---- for aioptions' hook on "was this button pressed" (game thread)
bool PressAccept();            // true once: the pause menu is to believe that A was pressed
bool TakeBack();               // B was pressed: true = it only closes the PLAYER SELECT submenu

}
