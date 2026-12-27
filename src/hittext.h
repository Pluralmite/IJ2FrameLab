// IJ2FrameLab - the advantage in the game's own hit text: "64.53  MID  +17".
// The practice HUD shows damage and height of every hit next to the fighter (PRACTICE OPTIONS > DAMAGE INFO). Its text is
// changed through the game's own functions, so font, place and animation are the game's.
#pragma once
namespace hittext {
bool InstallHooks();
bool Available();
void Advantage(int attacker, int value, bool kd);   // render thread: the advantage of the last exchange has just been measured
void GameThread();                                  // once per simulation tick
void Shutdown();
}
