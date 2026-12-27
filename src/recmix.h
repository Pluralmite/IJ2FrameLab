// IJ2FrameLab - dummy recordings: the parts that do not touch the game (host-tested, tests/recmix_test.cpp).
// A recording is one controller word per simulated frame, stored relative to the dummy's facing.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace rmix {

constexpr int kSlots = 6;
constexpr int kMaxFrames = 1800;   // 30 s
constexpr int kMaxLead = 15;       // a button this many frames after the first direction still counts as one motion

// the game's controller word. Xbox names: Y 10, A 20, X 40, B 80, START 100, BACK 200, stick clicks 400 / 800, LB 1000, RB 2000,
// LT 4000, RT 8000; the game adds one bit per diagonal itself
constexpr uint32_t kUp = 0x1, kDown = 0x2, kLeft = 0x4, kRight = 0x8, kStart = 0x100, kBack = 0x200, kClicks = 0xC00;
constexpr uint32_t kUL = 0x20000, kUR = 0x40000, kDL = 0x80000, kDR = 0x100000;
constexpr uint32_t kDirs = 0xF, kKeep = 0xF0FF;   // START, BACK and the stick clicks are never part of a recording

uint32_t Plain(uint32_t w);        // diagonal bits back to the two plain ones, everything we do not record removed
uint32_t Mirror(uint32_t w);       // left <-> right
uint32_t Dir8(uint32_t w);         // the one direction bit the game makes of a word (0 = none; opposite directions cancel)

using Words = std::vector<uint32_t>;
void Trim(Words& w);               // idle frames at both ends off
// Index of the first attack button when the frames before it are only the directions of its motion, else 0.
int LeadIn(const Words& w);
struct LeadPress { int before; uint32_t dir; };                 // direction (Dir8) pressed `before` frames ahead of the button
std::vector<LeadPress> LeadPresses(const Words& w);

// ---- what a recording does, in words: "1,1 > SCOOP"
struct Seen { int frame = 0; std::string name; };               // a move the frame meter saw the dummy do: frame of the recording, name ("" = unknown)
constexpr size_t kMaxLabel = 30;
std::string Describe(const Words& w, const std::vector<Seen>& seen);   // from the moves seen; without any, from the inputs alone

// ---- the file
enum class Chance { Normal, Rare, Often };
int Weight(Chance c);                                           // RARE 1 : NORMAL 3 : OFTEN 6
struct Stored { std::string who; int slot = 0; bool mix = true; Chance chance = Chance::Normal; std::string label; Words words; };
std::string FormatLine(const Stored& s);                        // "who slot mix+2*chance =1,1_>_SCOOP 2*5 22*3 ..."
bool ParseLine(const std::string& line, Stored& out);           // false (out untouched) when anything in it is wrong; the label may be missing

// ---- recording
class Recorder {
public:
    enum class State { Off, Release, Armed, Recording };
    enum class Result { None, Saved, Cancelled };
    void Arm();
    void Abort() { m_state = State::Off; m_words.clear(); }
    Result Finish();                 // the user ends it: saved, or cancelled when nothing had been entered yet
    // one simulated frame: the user's word as held and which way the dummy faces. START ends it.
    Result Step(uint32_t word, bool facing);
    State GetState() const { return m_state; }
    const Words& Data() const { return m_words; }
private:
    State m_state = State::Off;
    Words m_words;
};

// ---- what the dummy is doing, from the game's state flags
enum class Dummy { Free, Busy, Hit, Block, Down, GetUp };
class DummyState {
public:
    Dummy Step(uint32_t flags);
private:
    bool m_down = false, m_up = false;   // on the ground / getting up since then
    int m_zero = 0;                      // frames of "free" flags right after lying on the ground (the game shows up to 3)
};

// ---- when to play which recording
enum class When { Loop, WakeUp, AfterBlock, AfterHit };
enum class Gap { None, Short, Long, Random };
class Director {
public:
    explicit Director(uint32_t seed) : m_rng(seed ? seed : 1) {}
    struct Cfg { bool on = false; When when = When::Loop; Gap gap = Gap::Random; int weight[kSlots] = {}; };   // weight 0 = not to be played
    int Step(const Cfg& c, Dummy d);   // one simulated frame with nothing playing: the slot to start now, or -1
    void Ended() { m_wait = -1; }      // a recording ended or was stopped
    uint32_t Next(uint32_t n);         // 0 .. n-1
private:
    int Pick(const Cfg& c);
    uint32_t m_rng;
    int m_wait = -1;
    Dummy m_prev = Dummy::Free;
};

// The end of a playback: the last press can still wait in the game's buffer (a string goes on when its last hit can be chained), and giving
// the dummy back to the AI would throw it away. So it is kept, with nothing pressed, until its move is over.
class Tail {
public:
    static constexpr int kStart = 5, kMost = 180;   // frames a move may need to start; the longest wait
    void Start() { m_n = 0; }
    bool Step(Dummy d) { ++m_n; return m_n >= kMost || (m_n >= kStart && d != Dummy::Busy && d != Dummy::GetUp); }   // one frame; true: give it back
private:
    int m_n = 0;
};

// RESET BETWEEN RECORDINGS: the positions are reset 30 frames after a recording was played. While the dummy is being hit, lies on the ground
// or blocks, the user is still at it: the 30 frames start again when it is free.
class ResetAfter {
public:
    static constexpr int kFrames = 30;
    void Ended() { m_n = 0; }          // a recording is over
    void Forget() { m_n = -1; }
    bool Pending() const { return m_n >= 0; }
    bool Step(bool on, Dummy d) {      // one frame with nothing playing; true: reset now
        if (!on) m_n = -1;
        if (m_n < 0) return false;
        m_n = d == Dummy::Free || d == Dummy::Busy ? m_n + 1 : 0;
        if (m_n < kFrames) return false;
        m_n = -1;
        return true;
    }
private:
    int m_n = -1;
};

// Which slot random playback played: told only when the dummy is done, not when the inputs are over (a slow move starts later).
class Reveal {
public:
    static constexpr int kFree = 8;    // frames the dummy has been free
    void Ended(int slot) { m_next = slot; m_free = 0; }
    void Started() { if (m_next >= 0) { m_shown = m_next; m_next = -1; } }
    void Step(Dummy d) {
        if (m_next < 0) return;
        m_free = d == Dummy::Free ? m_free + 1 : 0;
        if (m_free >= kFree || d == Dummy::Hit || d == Dummy::Down) Started();
    }
    void Forget(int slot) { if (m_shown == slot) m_shown = -1; if (m_next == slot) m_next = -1; }
    void Clear() { m_shown = m_next = -1; }
    int Shown() const { return m_shown; }
    int Busy() const { return m_next; }     // the inputs are over, the dummy is not done yet
private:
    int m_shown = -1, m_next = -1, m_free = 0;
};

// ---- the two buttons of a fight: what a press means
enum class Act { None, Record, End, Full, Play, Stop, Empty, EndAndPlay };
struct PadState { bool on = false, playing = false, armed = false, recording = false; int firstEmpty = -1, ready = 0; };
Act PressRecord(const PadState& s);
Act PressPlay(const PadState& s);

}
