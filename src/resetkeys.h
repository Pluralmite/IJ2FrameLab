// IJ2FrameLab - RESET SHORTCUTS (offline practice only): RESET with a direction held chooses where the fighters go.
//
// The game resets to RESET POSITION and P1 POSITION of PRACTICE OPTIONS. Right before it does, the two are set from the direction, so everything
// else (distance, camera, meters, RESET BETWEEN RECORDINGS) is the game's own reset. The two rows are grey meanwhile and name the shortcuts.
#pragma once

namespace rkeys {

bool InstallHooks();                 // once, after ql::InstallHooks (the script calls); false = this game build is not recognised
bool Available();
void Shutdown();
void Tick(bool offlinePractice);     // render thread, every frame
void GameThread();                   // game thread, once per tick

extern bool g_enabled;               // the FRAME LAB option

}
