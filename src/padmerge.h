// IJ2FrameLab - the four XInput slots seen as one pad for the mod's own menus.
// The game gives every slot its own controller, so a pad in any slot moves its menus; the mod has to listen to all of
// them too (a second controller, a wheel or a virtual device often holds the first slot).
#pragma once
#include <atomic>
#include <cstdint>

namespace padm {
struct PadState {
    uint16_t buttons = 0;        // XINPUT_GAMEPAD wButtons
    int16_t lx = 0, ly = 0;      // left stick
    uint8_t rs = 0;              // right stick pushed: 1 up, 2 down, 4 left, 8 right
};

// Report() is called from the thread that polls XInput, the readers from the render thread.
class PadSet {
public:
    static constexpr unsigned kSlots = 4;
    void Report(unsigned slot, bool connected, const PadState& s);
    PadState Get() const;        // buttons of every connected pad, and the stick that is pushed furthest
    void Clear();

private:
    std::atomic<uint64_t> m_slot[kSlots] = {};
};
}
