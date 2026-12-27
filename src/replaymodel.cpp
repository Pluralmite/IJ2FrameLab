// IJ2FrameLab - see replaymodel.h
#include "replaymodel.h"
#include <algorithm>

namespace takem {

Do Model::Begin(Do what, int ms) {
    state_ = State::Count; why_ = Why::None;
    left_ = countAll_ = ms; frames_ = over_ = undrawn_ = 0; ++tries_;
    drawn_ = what != Do::Retry;
    if (drawn_) moment_ = frame_;
    return what;
}
Do Model::Leave() {
    const bool taken = Taken();
    state_ = State::Watch; why_ = Why::None;
    player_ = left_ = countAll_ = frames_ = over_ = tries_ = 0; ask_ = Ask::None;
    return taken ? Do::End : Do::None;
}

Do Model::Step(const In& in) {
    const uint32_t pressed = fresh_ ? 0 : in.held & ~held_;
    held_ = in.held; fresh_ = false;
    const int ms = (int)std::min<uint64_t>(ms_ && in.ms > ms_ ? in.ms - ms_ : 0, 100);   // a hitch is not part of the countdown
    ms_ = in.ms;
    const int run = in.frame > frame_ ? (int)std::min<uint32_t>(in.frame - frame_, 60) : 0;
    const bool back = in.frame < frame_;
    frame_ = in.frame;
    if (in.clock != clock_) { clockRuns_ = clockRuns_ || (!back && in.replay && state_ != State::Off && clock_ - in.clock == 1); clock_ = in.clock; sameClock_ = 0; }
    else if (back) sameClock_ = 0;
    else sameClock_ += run;
    if (!in.replay) {
        const bool drop = Taken();
        Leave();
        state_ = State::Off; ask_ = Ask::None; fresh_ = true; clockRuns_ = false;
        return drop ? Do::Drop : Do::None;
    }
    if (state_ == State::Off) state_ = State::Watch;
    if (in.ask != Ask::None) ask_ = in.ask;
    if (in.paused) return Do::None;
    if (in.scene) scene_ = kAfterScene; else if (scene_) scene_ = std::max(0, scene_ - std::max(run, 1));
    const bool scene = scene_ > 0;
    settle_ = scene || in.ready || ask_ == Ask::None ? 0 : settle_ + run;
    const bool wait = scene || (!in.ready && settle_ < kSettle);

    if (state_ == State::Watch) {
        if (!in.canTake && !in.between && !scene) { ask_ = Ask::None; return Do::None; }
        const Ask press = (pressed & kL3) ? Ask::Take1 : (pressed & kR3) ? Ask::Take2 : Ask::None;
        if (press != Ask::None) ask_ = press == ask_ ? Ask::None : press;     // the same click again while it waits: never mind
        if (ask_ != Ask::Take1 && ask_ != Ask::Take2) ask_ = Ask::None;
        if (ask_ == Ask::None || wait || in.between) return Do::None;
        player_ = ask_ == Ask::Take1 ? 1 : 2; tries_ = 0;
        ask_ = Ask::None;
        return Begin(player_ == 1 ? Do::Take1 : Do::Take2, kCountMs);
    }
    if ((pressed & (kL3 | kR3)) || (state_ == State::Over && (pressed & kB))) ask_ = Ask::End;
    else if (((pressed & kBack) || (state_ == State::Over && (pressed & kA))) && state_ != State::Count) ask_ = Ask::Retry;
    if (ask_ != Ask::End && (ask_ != Ask::Retry || state_ == State::Count)) ask_ = Ask::None;
    if (ask_ != Ask::None && !wait) {
        const bool end = ask_ == Ask::End;
        ask_ = Ask::None;
        return end ? Leave() : Begin(Do::Retry, kRetryMs);
    }
    if (state_ == State::Count) {
        if (!drawn_) drawn_ = in.frame != moment_ || ++undrawn_ >= 3;
        left_ -= ms;
        if (left_ <= 0) { left_ = 0; state_ = State::Play; }
        return Do::None;
    }
    if (state_ == State::Play) {
        if (!scene && (!clockRuns_ || sameClock_ <= 63)) frames_ += run;
        if (in.ko && !scene) over_ += run;
        if (over_ >= kAfterKo) { state_ = State::Over; why_ = Why::KO; }
        else if (!in.ko && frames_ >= kMaxFrames) { state_ = State::Over; why_ = Why::Time; }
    }
    return Do::None;
}

}
