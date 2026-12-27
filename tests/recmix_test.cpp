// Host-side test of the dummy recordings (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/recmix_test.cpp src/recmix.cpp -o /tmp/recmix_test && /tmp/recmix_test
#include "recmix.h"
#include <cstdio>
using namespace rmix;

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)

static const uint32_t A = 0x20, X = 0x40, RT = 0x8000;
static Words W(std::initializer_list<uint32_t> l) { return Words(l); }

TEST(mirror_swaps_left_and_right_only) {
    CHECK(Mirror(kLeft | A) == (kRight | A));
    CHECK(Mirror(kRight | kDown) == (kLeft | kDown));
    CHECK(Mirror(kUp | RT) == (kUp | RT));
    for (uint32_t w = 0; w < 0x10000; w += 7) CHECK(Mirror(Mirror(w & kKeep)) == (w & kKeep));
}
TEST(plain_unfolds_diagonals_and_drops_start_and_back) {
    CHECK(Plain(kDL | A) == (kDown | kLeft | A));
    CHECK(Plain(kUR) == (kUp | kRight));
    CHECK(Plain(kStart | kBack | X) == X);
    // what the game reports for each button of an Xbox pad (read in the game, 26 Dec): all of these are kept
    for (uint32_t b : {0x10u, 0x20u, 0x40u, 0x80u, 0x1000u, 0x2000u, 0x4000u, 0x8000u}) CHECK(Plain(b) == b);
    CHECK(kStart == 0x100 && kBack == 0x200);
}
TEST(dir8_matches_what_the_game_builds) {
    CHECK(Dir8(kDown | kRight | A) == kDR);
    CHECK(Dir8(kUp | kLeft) == kUL);
    CHECK(Dir8(kDown) == kDown);
    CHECK(Dir8(A) == 0);
    CHECK(Dir8(kLeft | kRight) == 0);          // opposite directions cancel
}
TEST(trim_removes_idle_ends_and_keeps_pauses_inside) {
    Words w = W({0, 0, A, 0, 0, X, 0, 0, 0});
    Trim(w);
    CHECK(w == W({A, 0, 0, X}));
    Words e = W({0, 0}); Trim(e); CHECK(e.empty());
}
TEST(lead_in_is_the_motion_before_the_first_button) {
    Words fireball = W({kDown, kDown, kDown | kRight, kRight, kRight | A, A});
    CHECK(LeadIn(fireball) == 4);
    auto p = LeadPresses(fireball);
    CHECK(p.size() == 3);
    CHECK(p.size() == 3 && p[0].before == 4 && p[0].dir == kDown && p[1].before == 2 && p[1].dir == kDR && p[2].before == 1 && p[2].dir == kRight);
    CHECK(LeadIn(W({A, 0})) == 0);
    CHECK(LeadPresses(W({A, 0})).empty());
    CHECK(LeadIn(W({kRight, kRight, 0})) == 0);              // no button at all: just a walk
    CHECK(LeadIn(W({kUp, kUp, 0, 0, A})) == 0);              // a jump with an attack is played as it was done
    Words walk(kMaxLead + 1, kRight); walk.push_back(kRight | A);
    CHECK(LeadIn(walk) == 0);                                 // walking up first is not a motion
}
TEST(lines_survive_a_round_trip) {
    Stored s; s.who = "char_superman_mstr"; s.slot = 3; s.mix = false; s.words = W({kDown, kDown, kRight | A, 0, 0, X});
    Stored r;
    CHECK(ParseLine(FormatLine(s), r));
    CHECK(r.who == s.who && r.slot == 3 && !r.mix && r.words == s.words);
}
TEST(bad_lines_are_refused) {
    Stored r; r.slot = 77;
    for (const char* l : {"", "# comment", "who", "who 0", "who 0 1", "who 6 1 2*5", "who -1 1 2*5", "who 0 6 2*5", "who 0 1 2*0", "who 0 1 2*", "who 0 1 zz*4",
                          "who 0 1 100*4", "who 0 1 2*5 4", "who 0 1 2*1801", "who 0 1 2*1000 4*1000", "who 0 1 2*99999999999", "who 0 1 0*5"})
        CHECK(!ParseLine(l, r));
    CHECK(r.slot == 77);
}
TEST(recorder_starts_with_the_first_input_and_ends_on_start) {
    Recorder r; r.Arm();
    CHECK(r.Step(kStart, true) == Recorder::Result::None);    // START still held from closing the menu
    CHECK(r.GetState() == Recorder::State::Release);
    r.Step(0, true);
    CHECK(r.GetState() == Recorder::State::Armed);
    r.Step(0, true); r.Step(0, true);
    r.Step(kRight, true); r.Step(kRight | A, true); r.Step(0, true); r.Step(0, true);
    CHECK(r.Step(kStart, true) == Recorder::Result::Saved);
    CHECK(r.Data() == W({kRight, kRight | A}));
    CHECK(r.GetState() == Recorder::State::Off);
}
TEST(start_before_any_input_cancels) {
    Recorder r; r.Arm(); r.Step(0, true);
    CHECK(r.Step(kStart, true) == Recorder::Result::Cancelled);
    CHECK(r.Data().empty() && r.GetState() == Recorder::State::Off);
}
TEST(the_input_that_picked_the_slot_is_not_recorded) {
    Recorder r; r.Arm();
    for (int i = 0; i < 20; ++i) r.Step(X, true);
    CHECK(r.GetState() == Recorder::State::Release);
    r.Step(0, true); r.Step(A, true); r.Step(0, true);
    CHECK(r.Step(kStart, true) == Recorder::Result::Saved);
    CHECK(r.Data() == W({A}));
}
TEST(recorder_stops_at_the_limit) {
    Recorder r; r.Arm(); r.Step(0, true);
    int n = 0;
    while (r.Step(kRight, true) == Recorder::Result::None && n < 5000) ++n;
    CHECK((int)r.Data().size() == kMaxFrames);
    CHECK(r.GetState() == Recorder::State::Off);
}
TEST(recordings_are_relative_to_the_facing) {
    Recorder a, b; a.Arm(); b.Arm(); a.Step(0, true); b.Step(0, false);
    a.Step(kRight, true); b.Step(kLeft, false);               // both walk forward
    a.Step(kStart, true); b.Step(kStart, false);
    CHECK(a.Data() == b.Data());
}
TEST(dummy_state_follows_the_flags) {
    DummyState s;
    CHECK(s.Step(0) == Dummy::Free);
    CHECK(s.Step(0x4A02) == Dummy::Block);
    CHECK(s.Step(0x4602) == Dummy::Hit);
    CHECK(s.Step(0x460D) == Dummy::Down);
    CHECK(s.Step(0x6202) == Dummy::GetUp);
    CHECK(s.Step(0x2003) == Dummy::GetUp);
    CHECK(s.Step(0) == Dummy::Free);
    CHECK(s.Step(0x2001) == Dummy::Busy);                     // a jump
    CHECK(s.Step(0x2003) == Dummy::Busy);                     // no knockdown before it
}
TEST(no_jump_is_a_knockdown) {   // measured in the game: neutral, forward and back jump, take-off then flight; the dummy's own air attacks
    for (uint32_t f : {0x200Eu, 0x2009u, 0x2004u, 0x2005u, 0x2006u, 0x2007u, 0x5204u, 0x520Eu, 0x520Du}) {
        DummyState s;
        CHECK(s.Step(f) == Dummy::Busy);
        CHECK(s.Step(0) == Dummy::Free);
    }
}
TEST(dummy_state_bridges_the_gap_before_the_get_up) {
    DummyState s;
    s.Step(0x460D);
    for (int i = 0; i < 3; ++i) CHECK(s.Step(0) == Dummy::Down);   // the flags read 0 for a few frames here
    CHECK(s.Step(0x6202) == Dummy::GetUp);
    s.Step(0); s.Step(0x460D);
    for (int i = 0; i < 3; ++i) s.Step(0);
    CHECK(s.Step(0) == Dummy::Free);                          // no get-up seen: free after all
}
TEST(own_moves_are_not_taken_for_hits) {
    DummyState s;
    CHECK(s.Step(0x420B) == Dummy::Busy);                     // after its own super
    CHECK(s.Step(0x14201) == Dummy::Busy);                    // a super's cinematic
    CHECK(s.Step(0x202) == Dummy::Busy);
    CHECK(s.Step(0x4B02) == Dummy::Block);
}
static Director::Cfg Cfg(When w, Gap g, std::initializer_list<int> slots) { Director::Cfg c; c.on = true; c.when = w; c.gap = g; for (int s : slots) c.weight[s] = true; return c; }
TEST(loop_picks_only_recordings_in_the_mix_and_all_of_them) {
    Director d(12345);
    auto c = Cfg(When::Loop, Gap::None, {0, 2, 5});
    int n[kSlots] = {};
    for (int i = 0; i < 3000; ++i) { int s = d.Step(c, Dummy::Free); CHECK(s >= 0 && s < kSlots); if (s >= 0) n[s]++; d.Ended(); }
    CHECK(n[1] == 0 && n[3] == 0 && n[4] == 0);
    CHECK(n[0] > 850 && n[2] > 850 && n[5] > 850);            // about a third each
}
TEST(nothing_plays_when_off_or_empty) {
    Director d(1);
    auto c = Cfg(When::Loop, Gap::None, {});
    for (int i = 0; i < 100; ++i) CHECK(d.Step(c, Dummy::Free) == -1);
    c = Cfg(When::Loop, Gap::None, {1}); c.on = false;
    for (int i = 0; i < 100; ++i) CHECK(d.Step(c, Dummy::Free) == -1);
}
TEST(loop_waits_until_the_dummy_is_free_and_then_the_pause) {
    Director d(1);
    auto c = Cfg(When::Loop, Gap::Short, {0});
    d.Ended();
    for (int i = 0; i < 500; ++i) CHECK(d.Step(c, i % 2 ? Dummy::Hit : Dummy::Down) == -1);
    int n = 0;
    while (d.Step(c, Dummy::Free) < 0 && n < 1000) ++n;
    CHECK(n == 30);
}
TEST(random_pause_varies_within_its_range) {
    Director d(99);
    auto c = Cfg(When::Loop, Gap::Random, {0});
    int lo = 9999, hi = 0;
    for (int k = 0; k < 400; ++k) { d.Ended(); int n = 0; while (d.Step(c, Dummy::Free) < 0 && n < 1000) ++n; lo = n < lo ? n : lo; hi = n > hi ? n : hi; }
    CHECK(lo >= 15 && lo < 30 && hi <= 150 && hi > 130);
}
TEST(wake_up_plays_once_when_the_dummy_gets_up) {
    Director d(1);
    auto c = Cfg(When::WakeUp, Gap::Long, {4});
    CHECK(d.Step(c, Dummy::Free) == -1); CHECK(d.Step(c, Dummy::Hit) == -1); CHECK(d.Step(c, Dummy::Down) == -1); CHECK(d.Step(c, Dummy::Down) == -1);
    CHECK(d.Step(c, Dummy::GetUp) == 4);
    CHECK(d.Step(c, Dummy::GetUp) == -1);
    CHECK(d.Step(c, Dummy::Block) == -1); CHECK(d.Step(c, Dummy::Free) == -1);
    d.Step(c, Dummy::Down);
    CHECK(d.Step(c, Dummy::Hit) == -1);                       // picked up off the ground: not a wake-up
}
TEST(after_block_plays_when_block_stun_ends) {
    Director d(1);
    auto c = Cfg(When::AfterBlock, Gap::Random, {3});
    CHECK(d.Step(c, Dummy::Block) == -1); CHECK(d.Step(c, Dummy::Block) == -1);
    CHECK(d.Step(c, Dummy::Hit) == -1);                       // the string opened it up
    CHECK(d.Step(c, Dummy::Free) == -1);
    d.Step(c, Dummy::Block);
    CHECK(d.Step(c, Dummy::Free) == 3);
    CHECK(d.Step(c, Dummy::Free) == -1);
}

// ---- odds, after a hit
TEST(slots_play_as_often_as_they_are_set_to) {
    Director d(7);
    Director::Cfg c; c.on = true; c.gap = Gap::None;
    c.weight[0] = Weight(Chance::Rare); c.weight[1] = Weight(Chance::Normal); c.weight[4] = Weight(Chance::Often);
    int n[kSlots] = {};
    for (int i = 0; i < 10000; ++i) { int s = d.Step(c, Dummy::Free); if (s >= 0) { ++n[s]; d.Ended(); } }
    CHECK(n[2] == 0 && n[3] == 0 && n[5] == 0 && n[0] + n[1] + n[4] == 10000);
    CHECK(n[0] > 800 && n[0] < 1200 && n[1] > 2700 && n[1] < 3300 && n[4] > 5600 && n[4] < 6400);   // 1 : 3 : 6
}
TEST(after_hit_plays_when_the_stun_ends_on_the_feet) {
    Director d(3);
    Director::Cfg c; c.on = true; c.when = When::AfterHit; c.weight[2] = 3;
    CHECK(d.Step(c, Dummy::Free) < 0 && d.Step(c, Dummy::Hit) < 0 && d.Step(c, Dummy::Hit) < 0);
    CHECK(d.Step(c, Dummy::Free) == 2 && d.Step(c, Dummy::Free) < 0);
    CHECK(d.Step(c, Dummy::Hit) < 0 && d.Step(c, Dummy::Down) < 0 && d.Step(c, Dummy::GetUp) < 0);   // knocked down: that is WAKE-UP
    CHECK(d.Step(c, Dummy::Block) < 0 && d.Step(c, Dummy::Free) < 0);
}

// ---- the two buttons
TEST(record_button) {
    PadState s; s.firstEmpty = 2;
    CHECK(PressRecord(s) == Act::Record);
    s.playing = true; s.on = true; CHECK(PressRecord(s) == Act::Record);      // stops the playback for it
    s = PadState(); s.armed = true; CHECK(PressRecord(s) == Act::End);        // before any input: cancelled
    s = PadState(); s.recording = true; CHECK(PressRecord(s) == Act::End);
    s = PadState(); s.firstEmpty = -1; CHECK(PressRecord(s) == Act::Full);
}
TEST(play_button) {
    PadState s; s.ready = 3;
    CHECK(PressPlay(s) == Act::Play);
    s.on = true; CHECK(PressPlay(s) == Act::Stop);
    s.on = false; s.playing = true; CHECK(PressPlay(s) == Act::Stop);         // a single try is stopped too
    s = PadState(); CHECK(PressPlay(s) == Act::Empty);
    s.recording = true; CHECK(PressPlay(s) == Act::EndAndPlay);
    s.recording = false; s.armed = true; CHECK(PressPlay(s) == Act::End);
}

TEST(what_played_shows_once_the_move_is_over) {
    Reveal r;
    CHECK(r.Shown() == -1);
    r.Ended(1);                                               // the inputs are over, the move is not
    CHECK(r.Busy() == 1);                                     // ... which RIGHT AWAY may tell
    for (int i = 0; i < 50; ++i) { r.Step(Dummy::Busy); CHECK(r.Shown() == -1); }
    for (int i = 0; i < Reveal::kFree; ++i) { CHECK(r.Shown() == -1); r.Step(Dummy::Free); }
    CHECK(r.Shown() == 1 && r.Busy() == -1);
    r.Ended(4); r.Step(Dummy::Busy); CHECK(r.Shown() == 1);   // until then the one before stays
    r.Step(Dummy::Hit); CHECK(r.Shown() == 4);                // the user beat it
    r.Ended(0); r.Started(); CHECK(r.Shown() == 0);           // the next one begins already
    r.Ended(2); for (int i = 0; i < 4; ++i) r.Step(Dummy::Free);
    r.Step(Dummy::Busy); r.Step(Dummy::Free); CHECK(r.Shown() == 0);   // free for a moment between two moves of a string
    r.Clear(); CHECK(r.Shown() == -1);
}
TEST(ending_a_recording) {
    Recorder r;
    CHECK(r.Finish() == Recorder::Result::None);
    r.Arm(); CHECK(r.Finish() == Recorder::Result::Cancelled && r.GetState() == Recorder::State::Off);
    r.Arm(); r.Step(0x400 | kLeft, true); r.Step(0x400, true); CHECK(r.GetState() == Recorder::State::Release);   // the stick is still pressed in
    r.Step(0, true); r.Step(X, true); r.Step(0, true);
    CHECK(r.Finish() == Recorder::Result::Saved && r.Data() == W({X}));
}

// ---- what a recording does, in words
static Words Line(const char* t) { Stored s; ParseLine(std::string("x 0 1 ") + t, s); return s.words; }
TEST(names_from_the_inputs) {
    CHECK(Describe(Line("40*3"), {}) == "1" && Describe(Line("2*3 22*3"), {}) == "D3" && Describe(Line("8*30 18*4"), {}) == "F2");
    CHECK(Describe(Line("40*3 0*9 40*3"), {}) == "1,1" && Describe(Line("40*3 0*9 40*3 0*9 10*3"), {}) == "1,1,2");
    CHECK(Describe(Line("2*3 4*3 10*3"), {}) == "DB2" && Describe(Line("4*3 8*3 10*3"), {}) == "BF2" && Describe(Line("2*3 0*2 2*3 20*3"), {}) == "DD3");
    CHECK(Describe(Line("9*4 0*20 20*4"), {}) == "J3" && Describe(Line("1000*3"), {}) == "THROW" && Describe(Line("C000*4"), {}) == "SUPER");
    CHECK(Describe(Line("40*3 0*60 2*3 22*3"), {}) == "1 > D3");
    CHECK(Describe(Line("1*5"), {}) == "JUMP" && Describe(Line("8*40"), {}) == "WALK IN" && Describe(Line("4*40"), {}) == "WALK BACK" && Describe(Line("2*40"), {}) == "DUCK");
    CHECK(Describe(Line("8*23 48*5 68*4 28*6 8*29 18*9 8*20"), {}) == "F1,3 > F2");   // two real recordings
    CHECK(Describe(Line("4*2 14*10 4*5 0*4 1*7 21*6 1*15"), {}) == "B2 > J3");
    CHECK(Describe(Line("4*20 24*4 4*8 8004*4"), {}) == "B3 MB" && Describe(Line("40*3 0*9 40*3 0*5 2*3 4*3 10*3"), {}) == "1,1 > DB2");
    CHECK(Describe(Line("8*3 0*3 8*3"), {}) == "DASH IN" && Describe(Line("60*3"), {}) == "THROW" && Describe(Line("4*3 0*3 6*3 46*3"), {}) == "D1");
}
TEST(names_from_the_frame_meter_come_first) {
    std::vector<Seen> s = {{6, "1"}, {20, "1,1"}, {34, "SCOOP"}};
    CHECK(Describe(Line("40*3 0*9 40*3 0*9 2*3 4*3 40*3"), s) == "1,1 > SCOOP");
    s = {{30, "J2"}, {60, "1"}};
    CHECK(Describe(Line("9*4 0*20 10*4 0*30 40*3"), s) == "J2 > 1");
    s = {{25, "F1"}, {51, "F1,3"}, {78, "F1,3,2"}};                          // the inputs alone read "F1,3 > F2"
    CHECK(Describe(Line("8*23 48*5 68*4 28*6 8*29 18*9 8*20"), s) == "F1,3,2");
    s = {{1, "HANDSPRING FORWARD THRUST KICK"}};                       // a throw has no name of its own
    CHECK(Describe(Line("1000*3"), s) == "THROW");
    s = {{10, ""}};                                                   // the meter saw a move but does not know it
    CHECK(Describe(Line("2*3 4*3 10*3"), s) == "DB2");
}
TEST(long_names_are_cut) {
    std::string t;
    for (int i = 0; i < 12; ++i) t += "40*3 0*60 2*3 22*3 0*60 ";
    const std::string d = Describe(Line(t.c_str()), {});
    CHECK(d.size() <= 30 && d.compare(d.size() - 3, 3, "...") == 0);
}
TEST(file_keeps_odds_and_name_and_reads_the_first_version) {
    Stored s; s.who = "char_aquaman_mstr"; s.slot = 3; s.mix = false; s.chance = Chance::Often; s.label = "1,1 > SCOOP"; s.words = Line("40*3 0*9 40*3");
    Stored r; CHECK(ParseLine(FormatLine(s), r));
    CHECK(r.slot == 3 && !r.mix && r.chance == Chance::Often && r.label == "1,1 > SCOOP" && r.words == s.words);
    CHECK(ParseLine("char_aquaman_mstr 0 1 8*23 48*5", r) && r.mix && r.chance == Chance::Normal && r.label.empty() && r.words.size() == 28);
    CHECK(!ParseLine("x 0 6 40*3", r) && !ParseLine("x 0 1 =A", r));
}

TEST(the_dummy_is_kept_until_its_last_press_has_come_out) {
    // 1,1: the second press waits in the game's buffer until the first hit can be chained (frame 18); the recorded inputs end at 15
    Tail t; t.Start(); int n = 0;
    while (!t.Step(n < 33 ? Dummy::Busy : Dummy::Free)) ++n;
    CHECK(n == 33);
    t.Start(); n = 0;   // a press right at the end: the move needs a moment to start
    while (!t.Step(n < 2 ? Dummy::Free : n < 20 ? Dummy::Busy : Dummy::Free)) ++n;
    CHECK(n == 20);
    t.Start(); n = 0;   // only walked: the AI is back almost at once
    while (!t.Step(Dummy::Free)) ++n;
    CHECK(n < 6);
    t.Start(); n = 0;   // blocking is the AI's business again
    while (!t.Step(n < 8 ? Dummy::GetUp : Dummy::Block)) ++n;
    CHECK(n == 8);
    t.Start(); n = 0;   // never for ever
    while (!t.Step(Dummy::Busy)) ++n;
    CHECK(n < 200);
}

// ---- positions are reset some time after a recording was played
static int FramesTo(ResetAfter& r, std::vector<Dummy> then) { for (int n = 1; n < 2000; ++n) if (r.Step(true, (size_t)n <= then.size() ? then[n - 1] : Dummy::Free)) return n; return -1; }
TEST(positions_are_reset_30_frames_after_a_recording) {
    ResetAfter r;
    CHECK(!r.Pending() && FramesTo(r, {}) == -1);       // nothing was played
    r.Ended(); CHECK(r.Pending() && FramesTo(r, {}) == 30 && !r.Pending());
    CHECK(FramesTo(r, {}) == -1);                       // once per recording
}
TEST(a_punish_is_not_cut_off_by_the_reset) {
    ResetAfter r; r.Ended();   // hit after 10 frames for 50, knocked down for 40, gets up for 20: 30 free frames from there
    std::vector<Dummy> d(10, Dummy::Free); d.insert(d.end(), 50, Dummy::Hit); d.insert(d.end(), 40, Dummy::Down); d.insert(d.end(), 20, Dummy::GetUp);
    CHECK(FramesTo(r, d) == 150);
    r.Ended(); CHECK(FramesTo(r, std::vector<Dummy>(25, Dummy::Block)) == 55);   // nor pressure on its block
    r.Ended(); CHECK(FramesTo(r, std::vector<Dummy>(100, Dummy::Busy)) == 30);   // it only jumps around: no reason to wait
}
TEST(no_reset_when_switched_off_or_called_off) {
    ResetAfter r; r.Ended();
    for (int i = 0; i < 100; ++i) CHECK(!r.Step(false, Dummy::Free));
    CHECK(!r.Pending());
    r.Ended(); r.Forget(); CHECK(!r.Pending() && FramesTo(r, {}) == -1);         // the user reset the positions himself, or stopped playback
}

int main() {
    RUN(positions_are_reset_30_frames_after_a_recording); RUN(a_punish_is_not_cut_off_by_the_reset); RUN(no_reset_when_switched_off_or_called_off);
    RUN(the_dummy_is_kept_until_its_last_press_has_come_out);
    RUN(mirror_swaps_left_and_right_only); RUN(plain_unfolds_diagonals_and_drops_start_and_back); RUN(dir8_matches_what_the_game_builds);
    RUN(trim_removes_idle_ends_and_keeps_pauses_inside); RUN(lead_in_is_the_motion_before_the_first_button);
    RUN(lines_survive_a_round_trip); RUN(bad_lines_are_refused);
    RUN(recorder_starts_with_the_first_input_and_ends_on_start); RUN(start_before_any_input_cancels); RUN(the_input_that_picked_the_slot_is_not_recorded);
    RUN(recorder_stops_at_the_limit); RUN(recordings_are_relative_to_the_facing);
    RUN(no_jump_is_a_knockdown); RUN(dummy_state_follows_the_flags); RUN(dummy_state_bridges_the_gap_before_the_get_up); RUN(own_moves_are_not_taken_for_hits);
    RUN(loop_picks_only_recordings_in_the_mix_and_all_of_them); RUN(nothing_plays_when_off_or_empty); RUN(loop_waits_until_the_dummy_is_free_and_then_the_pause);
    RUN(random_pause_varies_within_its_range); RUN(wake_up_plays_once_when_the_dummy_gets_up); RUN(after_block_plays_when_block_stun_ends);
    RUN(slots_play_as_often_as_they_are_set_to); RUN(after_hit_plays_when_the_stun_ends_on_the_feet); RUN(record_button); RUN(play_button); RUN(ending_a_recording); RUN(what_played_shows_once_the_move_is_over);
    RUN(names_from_the_inputs); RUN(names_from_the_frame_meter_come_first); RUN(long_names_are_cut); RUN(file_keeps_odds_and_name_and_reads_the_first_version);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
