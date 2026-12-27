// IJ2FrameLab - rewind and fast forward in a match replay: the rules. No game in here (host-tested, tests/scrubmodel_test.cpp).
// replay.cpp keeps the game's saves these points stand for and does what Step asks for, once per picture.
#pragma once
#include <cstdint>
#include <deque>

namespace scrub {

constexpr uint32_t kLT = 0x4000, kRT = 0x8000;            // the game's controller word
constexpr int kEvery = 4;                                 // frames from one save point to the next
constexpr int kDense = 20 * 60, kSparse = 16;             // points older than kDense frames are thinned out to one in kSparse
constexpr int kBefore = 3;                                // a point this close to a cutscene would run into it
constexpr uint32_t kRunUp = 12;                           // a super: from so many frames before it at normal speed
constexpr uint32_t kNever = 0xFFFFFFFFu;

// The save points, the newest first: one record for each save in the game's own list, in the same order. One without its data (thinned out, or
// used up: the game can go back to a save once) still has to be stepped over, so it keeps its place.
class Marks {
public:
    void Push(uint32_t frame, bool lands) { m_.push_front({frame, lands}); }
    void Pop(int n) { while (n-- > 0 && !m_.empty()) m_.pop_front(); }
    void Keep(int n) { while ((int)m_.size() > n) m_.pop_back(); }     // the list was full: the oldest went
    void Clear() { m_.clear(); }
    int Count() const { return (int)m_.size(); }
    bool Lands(int i) const { return m_[i].lands; }
    uint32_t Frame(int i) const { return m_[i].frame; }
    void Spent(int i) { m_[i].lands = false; }
    int Find(uint32_t to) const;                          // the newest one to land on at or before `to`; the oldest when all are later; -1 none
    uint32_t Oldest() const;                              // the first frame he can get to, kNever = none
    void Cutscene(uint32_t at);                           // one began at this frame
    int Thin() const;                                     // one whose data can go, -1 none
private:
    struct Mark { uint32_t frame; bool lands; };
    std::deque<Mark> m_;
};

// Has the fight been going on for a moment? In its first frames, and right after a cutscene, the game still sets the fighters up; going back to one of
// those does not do that again, and the match goes differently half a minute later.
constexpr uint32_t kSettle = 10;                          // frames
class Settled {
public:
    bool Step(bool good, uint32_t frame) {
        if (!good) { from_ = kNever; return false; }
        if (from_ == kNever) from_ = frame + kSettle;
        return frame >= from_ || frame + kSettle < from_; // the second: gone back since, and that only to where it was
    }
private:
    uint32_t from_ = kNever;
};

enum class Dir { None, Back, Forward };

struct In {
    bool on = false;            // a replay runs and nobody has taken over
    bool paused = false;        // its pause menu is open
    bool scene = false;         // a cutscene or a super runs, all of it: cannot be left backwards, nor be run faster
    uint32_t super = 0;         // a super (or a throw into another part of the stage) began at this frame, in the last picture
    uint32_t held = 0;
    uint32_t frame = 0;
    uint32_t oldest = kNever;   // Marks::Oldest
    uint64_t ms = 0;
};
struct Out {
    bool back = false;          // show the fight at frame `to`
    uint32_t to = 0;
    int extra = 0;              // frames to run on top of one in this picture
};

class Scrub {
public:
    Out Step(const In& in);
    Dir Now() const { return dir_; }
    int Speed() const { return dir_ == Dir::None ? 1 : speed_; }
    bool Waiting() const { return waiting_; }             // goes back when the cutscene is over
    bool AtStart() const { return atStart_; }
private:
    Dir dir_ = Dir::None;
    int speed_ = 1, quietScene_ = 0;
    bool waiting_ = false, atStart_ = false, scene_ = false;
    uint32_t quiet_ = 0, sceneFrom_ = 0;
    int ran_ = 0;                                         // on top in the picture before this one
    uint32_t slowTo_ = 0;                                 // a super begins there: no faster until then
    uint64_t since_ = 0, ms_ = 0;
    double at_ = 0;                                       // the frame he is at while going back
};

int SpeedAfter(uint64_t ms);                              // how fast after holding this long: 2, 4, 8

}
