// IJ2FrameLab - see aimodel.h
#include "aimodel.h"

namespace aim {
using rmix::Chance;

Mode NextMode(Mode m, int dir) {
    int at = m.on ? 1 + (int)m.when : 0;
    at = (at + (dir < 0 ? 4 : 1)) % 5;
    m.on = at > 0;
    if (at) m.when = (rmix::When)(at - 1);
    return m;
}
const char* ModeText(Mode m) {
    static const char* const t[] = {"ANY TIME", "WAKE-UP", "AFTER BLOCK", "AFTER HIT"};
    return m.on ? t[(int)m.when & 3] : "OFF";
}
const char* GapText(rmix::Gap g) {
    static const char* const t[] = {"NONE", "SHORT", "LONG", "RANDOM"};
    return t[(int)g & 3];
}

void NextSlot(bool& mix, Chance& c, int dir) {
    static const Chance order[3] = {Chance::Rare, Chance::Normal, Chance::Often};
    int at = !mix ? 0 : c == Chance::Rare ? 1 : c == Chance::Often ? 3 : 2;
    at = (at + (dir < 0 ? 3 : 1)) % 4;
    mix = at > 0;
    if (at) c = order[at - 1];
}
const char* SlotText(bool filled, bool mix, Chance c) { return !filled ? "EMPTY" : !mix ? "OFF" : c == Chance::Rare ? "RARE" : c == Chance::Often ? "OFTEN" : "NORMAL"; }
std::string SlotName(int slot, const std::string& what) { return "SLOT " + std::to_string(slot + 1) + (what.empty() ? "" : "  -  " + what); }

}
