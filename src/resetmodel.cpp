// IJ2FrameLab - see resetmodel.h
#include "resetmodel.h"
#include "recmix.h"

namespace resetm {
using namespace rmix;

uint32_t Held(const uint32_t* words, int count) {
    uint32_t w = 0;
    for (int i = 0; i < count; ++i) if (words[i] & (kBack | kStart)) w |= words[i];
    return w;
}
uint32_t WithoutUp(uint32_t w) {
    if (w & kUL) w |= kLeft;
    if (w & kUR) w |= kRight;
    return w & ~(kUp | kUL | kUR);
}
Spot Usable(Spot s) {
    if (s.position < Centre || s.position > RightEnd) s.position = Centre;
    s.p1Right = s.p1Right != 0;
    return s;
}
Spot Next(Spot now, uint32_t held) {
    Spot s = Usable(now);
    uint32_t d = Plain(held) & kDirs;
    if ((d & (kLeft | kRight)) == (kLeft | kRight)) d &= ~(kLeft | kRight);
    if (d & kLeft) s.position = LeftEnd;
    else if (d & kRight) s.position = RightEnd;
    else if ((d & (kUp | kDown)) == kDown) s.position = Centre;
    else if ((d & (kUp | kDown)) == kUp) s.p1Right = !s.p1Right;
    return s;
}

}
