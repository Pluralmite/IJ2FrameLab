#pragma once
// Normals as practice REVERSAL ATTACK choices.
//
// The game keeps, per AI fighter, two lists of "commands" the practice dummy may use: one for its reversal and one for
// its wake-up attack (special moves, throw, back dash, super). A command is a name plus the inputs that perform it.
// In an offline practice fight this module adds commands for the basic attacks (1, 2, 3 alone and with a direction,
// and meter-burn B3 / F3; no jump attacks or strings) to both lists, so the game's own AI OPTIONS rows offer them.
// The game plays a command's inputs before the dummy can press a button, which only a special move survives, so the
// game's "perform command" function is hooked and ours are played on the first frame a press can register; for the
// meter-burn versions the meter-burn button follows a few frames into the attack. The added entries are taken out
// again when the fight is over, the option is switched off or the mod unloads.
#include <cstdint>
#include <string>

namespace revn {

// Render thread, every frame. offlinePractice: in a practice-mode fight.
void Tick(bool offlinePractice);

// The game's practice settings (GPracticeInfo), or 0 when this game build is not recognised. Looked up once.
uintptr_t PracticeInfo();

// Takes the appended entries out again. Safe to call more than once.
void Shutdown();

// One line for the log / settings window.
const char* Status();

// Game thread, once per simulated frame: the two fighters' state flags.
void OnSimFrame(unsigned long long frame, unsigned p1Flags, unsigned p2Flags);

// Once, after MinHook is initialised. False when this game build is not recognised.
bool InstallHooks();

// Text hook (game thread). IsRowKey: [section, key] asks for one of our rows. BaseKey: the game's own key for that
// attack. Label: the row text, given the game's own text for the attack ("B1 - Low Burn", "F3 MB - ...").
bool IsRowKey(const char* section, const char* key);
std::string BaseKey(const char* key);
const wchar_t* Label(const char* key, const wchar_t* gameText);

extern bool g_enabled;   // FRAME LAB option: REVERSAL NORMALS

// Test helper (bot command "pinfo"): write one byte of the game's practice settings, e.g. the reversal selection.
void DebugSet(unsigned offset, unsigned value);
// Test helper (bot command "revdbg 1"): log the fighter's flags on every frame of a request.
void DebugLog(int on);

// Pure helper (tested on the host): is this command name a basic attack that may be offered?
// "SU_ATTACK2TOWARDS" yes; "SU_ATTACK1_1", "SU_AIR_ATTACK1", "SU_ATTACK3AWAYMB", "SU_HeatVision" no.
bool IsOfferedNormal(const std::string& name);

}
