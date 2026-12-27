// IJ2FrameLab - see padmerge.h
#include "padmerge.h"
#include <cstdlib>

namespace padm {
namespace {
// one slot in one atomic word: bit 63 = connected, then right stick, stick and buttons
constexpr uint64_t kConnected = 1ull << 63;
uint64_t Pack(const PadState& s) {
    return kConnected | ((uint64_t)(s.rs & 15) << 48) | ((uint64_t)(uint16_t)s.ly << 32) | ((uint64_t)(uint16_t)s.lx << 16) | s.buttons;
}
PadState Unpack(uint64_t v) {
    PadState s;
    s.buttons = (uint16_t)v;
    s.lx = (int16_t)(uint16_t)(v >> 16);
    s.ly = (int16_t)(uint16_t)(v >> 32);
    s.rs = (uint8_t)((v >> 48) & 15);
    return s;
}
int Push(const PadState& s) { return std::abs((int)s.lx) + std::abs((int)s.ly); }
}

void PadSet::Report(unsigned slot, bool connected, const PadState& s) {
    if (slot >= kSlots) return;
    m_slot[slot] = connected ? Pack(s) : 0;
}

PadState PadSet::Get() const {
    PadState out;
    int best = -1;
    for (const auto& a : m_slot) {
        const uint64_t v = a.load();
        if (!(v & kConnected)) continue;
        const PadState s = Unpack(v);
        out.buttons |= s.buttons;
        out.rs |= s.rs;
        if (Push(s) > best) { best = Push(s); out.lx = s.lx; out.ly = s.ly; }
    }
    return out;
}

void PadSet::Clear() {
    for (auto& a : m_slot) a = 0;
}
}
