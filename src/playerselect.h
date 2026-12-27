// IJ2FrameLab - PLAYER SELECT in the practice pause menu opens three rows: CHARACTER SELECT, CHANGE CHARACTERS, CHANGE STAGE (offline practice only).
//
// The rows are a menu of ours, shown by the game's own menu script the way its main menu shows submenus, so looks, cursor, sounds and mouse are the
// game's. B and the right mouse button go back to the pause menu. What the two new rows open is drawn by the mod (ui.cpp, pickmodel.*).
#pragma once
#include <cstdint>

namespace psel {

enum class Open { None, Characters, Stage };

bool Row(uint32_t function);              // game thread: the pause menu starts a row; true = it was ours (or PLAYER SELECT) and is taken care of
const wchar_t* OnTextKey(const char* key);// text of our rows, nullptr = not ours
bool InSubmenu();
bool GoBack();                            // game thread: B was pressed; false = not in the submenu
bool BackPending();                       // game thread: true once, right after GoBack: "A was pressed" makes the menu call Row, which goes back
void Closed();                            // the pause menu is closed
Open TakeOpen();                          // render thread: true once after CHANGE CHARACTERS / CHANGE STAGE was picked

// what the game does not let him pick (read when the submenu opens; indices as in pickmodel.h)
void Locks(bool* lockedChar, bool* hiddenChar, bool* lockedStage);

}
