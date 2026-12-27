// IJ2FrameLab - replay takeover: the rules. What a press, a KO or the clock means in each state; no game in here (host-tested,
// tests/replaymodel_test.cpp). replay.cpp does what Step asks for.
#pragma once
#include <cstdint>

namespace takem {

// the game's controller word (gameinput.h)
constexpr uint32_t kA = 0x20, kB = 0x80, kStart = 0x100, kBack = 0x200, kL3 = 0x400, kR3 = 0x800;
constexpr uint32_t kNotForFighter = kStart | kBack | kL3 | kR3;

enum class State { Off, Watch, Count, Play, Over };       // no replay / it runs / taken over, stands still before it starts / he plays / it stopped
enum class Why { None, KO, Time };
enum class Do { None, Take1, Take2, Retry, End, Drop };   // Take: keep this moment; Retry: back to it; End: back to it and let the replay go on; Drop: the replay is gone
enum class Ask { None, Take1, Take2, Retry, End };        // from the pause menu or a key

constexpr int kCountMs = 1500, kRetryMs = 900, kAfterKo = 72, kAfterScene = 4, kSettle = 300, kMaxFrames = 10 * 60;   // a try lasts ten seconds of the match clock

struct In {
    bool replay = false;        // the game plays a replay back
    bool paused = false;        // its pause menu is open
    bool canTake = false;       // both fighters are there and the match is not decided
    bool between = false;       // a health bar is gone and the next one has not started: the fight goes on in a moment
    bool ko = false;            // the match is decided
    bool scene = false;         // a cutscene plays (super, clash, throw): the game cannot go back to a moment from inside one
    bool ready = true;          // the fighters look as they did at the moment (as usual, before there is one): then it can
    uint32_t held = 0;          // on his devices
    uint32_t frame = 0;         // of the match
    int clock = 0;              // the match clock: whole seconds; it stands still between health bars, in a clash and in a super
    uint64_t ms = 0;
    Ask ask = Ask::None;
};

class Model {
public:
    Do Step(const In& in);
    State Now() const { return state_; }
    int Player() const { return player_; }                // 0 none, 1, 2: whom he controls
    bool Taken() const { return player_ != 0; }
    bool HandsOn() const { return state_ != State::Count; }   // what he presses is for the fighter
    bool Still() const { return (state_ == State::Count && drawn_) || (state_ == State::Over && ask_ == Ask::None); }   // the fight stands still
    int Leaving() const { return !Taken() ? 0 : ask_ == Ask::Retry ? 1 : ask_ == Ask::End ? 2 : 0; }     // wants out of a cutscene: 1 to try again, 2 to give control back
    int Waiting() const { return !Taken() ? ask_ == Ask::Take1 ? 1 : ask_ == Ask::Take2 ? 2 : 0 : 0; }   // takes over when the fight goes on
    Why Reason() const { return why_; }
    float CountLeft() const { return state_ == State::Count && countAll_ ? (float)left_ / countAll_ : 0; }   // 1 .. 0
    int CountMs() const { return state_ == State::Count ? left_ : 0; }
    int Frames() const { return frames_; }                // played since the moment, this try
    float SecondsLeft() const { return frames_ < kMaxFrames ? (kMaxFrames - frames_) / 60.f : 0; }
    int Tries() const { return tries_; }

private:
    Do Begin(Do what, int ms);
    Do Leave();
    State state_ = State::Off;
    Why why_ = Why::None;
    Ask ask_ = Ask::None;
    int player_ = 0, left_ = 0, countAll_ = 0, frames_ = 0, over_ = 0, tries_ = 0, scene_ = 0, settle_ = 0;
    uint32_t held_ = 0, frame_ = 0;
    uint64_t ms_ = 0;
    uint32_t moment_ = 0;                                 // the frame he goes back to
    bool drawn_ = true;                                   // the picture shows it: the game draws nothing new while the fight stands still, so after going back one frame runs
    int undrawn_ = 0;
    int clock_ = 0, sameClock_ = 0;                       // sameClock: frames since it changed
    bool clockRuns_ = false;                              // it has been seen running in this replay
    bool fresh_ = true;
};

// What the fighter gets of his devices. Buttons that were down while a menu was open stay out until they are let go.
class Hands {
public:
    void Menu(uint32_t held) { quiet_ |= held; }
    uint32_t Word(uint32_t held) { quiet_ &= held; return held & ~quiet_ & ~kNotForFighter; }
private:
    uint32_t quiet_ = 0;
};

}
