// IJ2FrameLab - which presses the extended input buffer may repeat (host-tested, tests/latepress_test.cpp).
// Buttons pressed while P1 cannot act yet, up to a few frames early, are pressed again on the first frame he can.
#pragma once
#include <cstdint>
#include <vector>

namespace late {

struct Press { uint64_t tick; uint16_t buttons; bool gameHasIt; };

class Buffer {
public:
    void Add(uint64_t tick, uint16_t buttons, bool paused);        // a button went down; tick = the last simulated frame, paused = in the pause menu
    // once per simulated frame. True on the first frame P1 can act again: during = what was pressed since he could not
    bool Tick(uint64_t tick, bool busy, bool gameHasOne, std::vector<Press>& during);
    // the buttons to press again: those of the last few frames, unless the game keeps one of the presses itself
    static uint16_t Again(const std::vector<Press>& during, uint64_t tick, int window);
private:
    std::vector<Press> m_presses;
    uint64_t m_last = 0, m_since = 0;                              // m_since: the frame from which he could not act
    bool m_busy = false;
};

}
