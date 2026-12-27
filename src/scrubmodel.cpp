// IJ2FrameLab - see scrubmodel.h
#include "scrubmodel.h"

namespace scrub {

int Marks::Find(uint32_t to) const {
    int last = -1;
    for (int i = 0; i < Count(); ++i) if (m_[i].lands) { last = i; if (m_[i].frame <= to) break; }
    return last;
}
uint32_t Marks::Oldest() const {
    for (int i = Count(); i-- > 0;) if (m_[i].lands) return m_[i].frame;
    return kNever;
}
void Marks::Cutscene(uint32_t at) {
    for (int i = 0; i < Count() && m_[i].frame + kBefore > at; ++i) m_[i].lands = false;
}
int Marks::Thin() const {
    int newer = -1, old = -1;                             // the landing ones before and at i
    for (int i = 0; i < Count(); ++i) {
        if (!m_[i].lands) continue;
        if (old >= 0) {
            if (newer >= 0 && m_[newer].frame - m_[i].frame <= (uint32_t)kSparse) return old;
            newer = old; old = -1;
        }
        if (m_[0].frame - m_[i].frame > (uint32_t)kDense) old = i; else newer = i;
    }
    return -1;
}

int SpeedAfter(uint64_t ms) { return ms < 700 ? 2 : ms < 2000 ? 4 : 8; }

Out Scrub::Step(const In& in) {
    Out out;
    const uint64_t dt = ms_ && in.ms > ms_ ? (in.ms - ms_ > 50 ? 50 : in.ms - ms_) : 0;
    ms_ = in.ms;
    const uint32_t both = kLT | kRT, held = in.held & both;
    if (!in.on || in.paused) {                            // LT and RT mean something else there
        quiet_ = held; dir_ = Dir::None; atStart_ = false;
        if (!in.on) { waiting_ = scene_ = false; ran_ = 0; slowTo_ = 0; }
        return out;
    }
    quiet_ &= held;
    const uint32_t now = held & ~quiet_;
    const int ran = ran_;
    ran_ = 0;
    // A super begins while the fight runs faster. Its first frames have to run one per picture, or its cutscene begins at another frame than it did in the
    // match. The game has stopped the picture there: a few frames back, and at normal speed into it. (Later there is no way back until it is over.)
    if (in.super && ran && in.oldest != kNever && in.oldest < in.super) {
        out.back = true;
        out.to = in.super > in.oldest + kRunUp ? in.super - kRunUp : in.oldest;
        slowTo_ = in.super;
        speed_ = 1;
        return out;
    }
    if (in.scene || in.frame > slowTo_ + kEvery || in.frame + 4 * kRunUp < slowTo_) slowTo_ = 0;
    if (in.scene && !scene_) sceneFrom_ = in.frame;
    if (in.scene) quietScene_ = 0; else if (scene_) quietScene_ = 1; else if (quietScene_) ++quietScene_;
    scene_ = in.scene;

    if (now == kRT) {
        waiting_ = atStart_ = false;
        if (dir_ != Dir::Forward) { dir_ = Dir::Forward; since_ = in.ms; }
        speed_ = in.scene || slowTo_ ? 1 : SpeedAfter(in.ms - since_);
        out.extra = ran_ = speed_ - 1;
        return out;
    }
    if (now == kLT && in.scene) waiting_ = true;
    if (waiting_) {                                       // out of a cutscene only when it is over: then to just before it
        dir_ = Dir::None; atStart_ = false;
        if (in.scene || quietScene_ < 4) return out;
        waiting_ = false;
        if (in.oldest > sceneFrom_) return out;           // it changed the stage: there is no way back to before it
        out.back = true;
        at_ = out.to = sceneFrom_;
        if (now == kLT) { dir_ = Dir::Back; since_ = in.ms; speed_ = SpeedAfter(0); }
        return out;
    }
    if (now != kLT || in.oldest == kNever) { dir_ = Dir::None; atStart_ = false; return out; }
    if (dir_ != Dir::Back) { dir_ = Dir::Back; since_ = in.ms; at_ = in.frame; }
    speed_ = SpeedAfter(in.ms - since_);
    at_ -= speed_ * 60.0 * dt / 1000;
    atStart_ = at_ <= in.oldest;
    if (atStart_) at_ = in.oldest;
    out.back = true;
    out.to = (uint32_t)at_;
    return out;
}

}
