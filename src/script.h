// IJ2FrameLab - the game's menu scripts (MKScript): calling the functions they call, and starting one of theirs.
// Everything here works only on the game thread while a script is running, i.e. from a hook on one of those functions.
#pragma once
#include <cstdint>
#include <initializer_list>

namespace script {

constexpr uint32_t Hash(const char* name) {      // the scripts' name hash (FNV-1)
    uint32_t h = 0x811c9dc5u;
    while (*name) h = (h * 0x1000193u) ^ (uint8_t)*name++;
    return h;
}

bool Init();                                     // once; false = this game build is not recognised
bool Ready();                                    // Init found it all
uintptr_t Native(uint32_t hash);                 // the wrapper behind a script call (reads its arguments from the script), 0 = not found
uint64_t Arg(int i);                             // the current call's arguments (8 bytes each)
void SetArg(int i, uint64_t v);
uint64_t Result();                               // of the call that has just been made
void SetResult(uint64_t v);
uint64_t Call(uint32_t hash, std::initializer_list<uint64_t> args);   // calls a native; arguments and result of the running call stay as they were
bool Running(uint32_t hash);                      // the current call comes from this script function
// a script function: it runs as soon as the current call is over. A script knows its own functions and those it uses of other files; `via` names one of the
// latter for a function of that file that it does not use itself.
bool Run(uint32_t hash, std::initializer_list<uint64_t> args, uint32_t via = 0);

}
