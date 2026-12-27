// IJ2FrameLab - input buffer probe + optional extended input buffer (XInput)
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace ibuf {
struct ProbeRow {
    uint64_t pressTick;
    int framesEarly;      // >0: pressed this many ticks before the first free tick; 0 = on the free tick; <0 = after
    bool cameOut;         // a new attack started within 2 ticks of becoming free
    bool gameBuffered;    // game's own buffered-move slot was set after the press
    bool injected;        // our extended buffer re-pressed it
    uint16_t buttons;
};

void Init();                         // hooks XInputGetState
void OnTick(uint64_t tick, bool p1Valid, uint32_t p1StateFlags, uintptr_t p1Obj, bool newAttackStarted);
// settings
extern bool g_enabled;               // extended buffer on/off
extern int g_window;                 // frames
extern bool g_probe;
std::vector<ProbeRow> Rows();
int GameBufferSlot();                // last value of the game's buffered-move slot (-1 = none)
std::string Status();
// most recent attack button pressed on pad 1 (XInput bits) and the d-pad/stick direction bits held with it
void LastPress(uint16_t& buttons, uint16_t& dirs);
// numbered press history: PressSeq() = number of the latest press; Press(n) = that press (false if too old)
uint32_t PressSeq();
// the mod's own menu owns every pad while open: the game sees neutral pads (and each pad stays neutral after closing
// until it has been let go, so the press that closed it does not reach the game's menu)
void SetCapture(bool on);
// input changes (extended buffer, scripted test input) are only allowed in practice mode
void SetAllowed(bool on);
void SetVirtualPad(bool on);
void SetBotMenus(bool on);
bool Allowed();                // practice fight running     // scripted input allowed on menus (never in a fight outside practice mode)   // keep a neutral pad 1 connected when no controller is (scripted testing)
// the pads in all four XInput slots as one, for the mod's own menus (the game listens to every slot too)
void RealPad(uint16_t& buttons, int16_t& lx, int16_t& ly);
uint8_t RealRightStick();      // 1 up, 2 down, 4 left, 8 right
// test helpers: move the first pad (real or scripted) to another slot / listen to the first slot only as 1.1 did
void SetTestSlot(unsigned slot);
void SetTestFirstSlotOnly(bool on);
void SetBotBuffer(bool on);    // scripted presses go through the extended buffer like real ones (off: scripts are played to the frame)
bool GetPress(uint32_t n, uint16_t& buttons, uint16_t& dirs);
}
