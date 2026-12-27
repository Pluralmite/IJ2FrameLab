// IJ2FrameLab - see latepress.h
#include "latepress.h"

namespace late {

void Buffer::Add(uint64_t tick, uint16_t buttons, bool paused) {
    if (paused) return;                                            // meant for the menu; the frame counter stands still meanwhile
    m_presses.push_back({tick, buttons, false});
    if (m_presses.size() > 32) m_presses.erase(m_presses.begin());
}
bool Buffer::Tick(uint64_t tick, bool busy, bool gameHasOne, std::vector<Press>& during) {
    during.clear();
    if (tick < m_last) { m_presses.clear(); m_since = 0; m_busy = false; }   // the counter starts again with every fight: what was pressed before is not for this one
    m_last = tick;
    if (gameHasOne) for (Press& p : m_presses) if (p.tick > m_since) p.gameHasIt = true;
    if (busy && !m_busy) m_since = tick;
    const bool free = !busy && m_busy;
    if (free) {
        for (const Press& p : m_presses) if (p.tick > m_since) during.push_back(p);   // not the press that started it
        m_presses.clear();
    }
    m_busy = busy;
    return free;
}
uint16_t Buffer::Again(const std::vector<Press>& during, uint64_t tick, int window) {
    uint16_t b = 0;
    for (const Press& p : during) {
        if (p.gameHasIt) return 0;
        if ((int)(tick - p.tick) <= window) b |= p.buttons;
    }
    return b;
}

}
