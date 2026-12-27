#pragma once
#include <cstdint>
// FRAME LAB row in the practice pause menu.
//
// The game keeps MKScript/PauseMenu.mko in memory as one block identical to the file. In an offline practice fight this
// module finds that block, applies the edits from pmpatch (the practice menu is then built with a ninth item, FRAME LAB, under PRACTICE OPTIONS) and puts
// the original bytes back as soon as the fight is over or the mod unloads. The row's text comes from the game's text
// lookup (see OnTextKey). Whether the row was started (A, Enter, a click) comes from quickload's hook on the call with which the menu starts any
// row; only where that is not available is the cursor read from the shared menu script's state, which has to be searched for. No game file is changed.
namespace pm {

// Render thread, every frame. offlinePractice: in a practice-mode fight; paused: the pause menu is open.
// rootMenu: false while a submenu of ours is showing (the search for the menu state would find nothing).
void Tick(bool offlinePractice, bool paused, bool rootMenu);

// Game thread, from the text-lookup hook. Returns the text for our row, or nullptr for every other key.
const wchar_t* OnTextKey(const char* section, const char* key);

// The game starts our row: said by the hook on the game thread, taken once by the render thread. UseSignal: the hook is there.
constexpr uint32_t kRowFunction = 0x890e186c;     // the row's function in the menu script: an empty one
void UseSignal();
bool HasSignal();
void RowStarted();
bool TakeStarted();

// Without the signal: true while the pause menu's cursor is on FRAME LAB (every pointer on the way is re-validated on each call).
bool RowHighlighted();

// Puts the original bytes back if the block is patched and stops the search thread. Safe to call more than once.
void Shutdown();

// True when this game version's pause-menu script is not the one the edits were made for: the row cannot be added.
bool RowUnavailable();

// One line for the log: "off", "searching", "patched", "not patching (<reason>)" ...
const char* Status();

}
