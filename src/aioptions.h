// IJ2FrameLab - the dummy recordings inside the game's own AI OPTIONS (offline practice only).
//
// The panel of AI OPTIONS has a finished layout for 18 rows and the game uses 15. The three others become RANDOM RECORDINGS, PAUSE BETWEEN
// RECORDINGS and EDIT RECORDINGS; the last one turns the same panel into the list of the six slots. Rows, cursor, sounds, mouse and button
// prompts are the game's; its script is told "row 0, nothing changed" while the cursor is on a row of ours. aimodel.* has the texts and values.
#pragma once

namespace aiopt {

bool InstallHooks();         // once, after MinHook is initialised and drec's hooks are in; false = this game build is not recognised
bool Available();
void Tick(bool offlinePractice);   // render thread, every frame
void GameThread(bool paused);      // game thread, once per tick
void Shutdown();             // takes the rows out again; call before the hooks are removed
bool TakeSave();             // true once after an option changed that belongs into the options file

}
