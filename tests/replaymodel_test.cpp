// Host-side test of the replay takeover rules (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/replaymodel_test.cpp src/replaymodel.cpp -o /tmp/take_test && /tmp/take_test
#include "replaymodel.h"
#include <cstdio>
#include <initializer_list>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using namespace takem;

// a replay at 60 pictures a second; like the game it goes back to the kept moment and stands still when told
struct Sim {
    Model m;
    In in;
    uint32_t kept = 0, keptRan = 0, ran = 0;
    bool clock = false;         // the match clock runs
    Sim() { in.replay = in.canTake = true; in.frame = 1000; in.ms = 50000; }
    Do Tick(uint32_t held = 0) {
        in.held = held;
        const Do d = m.Step(in);
        in.ask = Ask::None;
        if (d == Do::Take1 || d == Do::Take2) { kept = in.frame; keptRan = ran; }
        if (d == Do::Retry || d == Do::End) { in.frame = kept; ran = keptRan; in.ko = false; }
        in.ms += 17;
        if (!m.Still() && !in.paused) { ++in.frame; if (clock) ++ran; }
        in.clock = 234 - (int)ran / 60;
        return d;
    }
    Do Run(int n, uint32_t held = 0) { Do d = Do::None; for (int i = 0; i < n; ++i) { const Do x = Tick(held); if (x != Do::None) d = x; } return d; }
    void TakeP(int p) { Tick(); Tick(p == 1 ? kL3 : kR3); Run(kCountMs / 17 + 3); }
};

TEST(the_stick_clicks_take_a_fighter) {
    Sim a, b;
    CHECK(a.Run(5) == Do::None && a.m.Now() == State::Watch && !a.m.Taken());
    CHECK(a.Tick(kL3) == Do::Take1 && a.m.Player() == 1 && a.m.Now() == State::Count && a.m.Still());
    b.Run(5);
    CHECK(b.Tick(kR3) == Do::Take2 && b.m.Player() == 2);
}
TEST(the_countdown_ends_and_he_plays) {
    Sim s;
    s.Tick(); s.Tick(kL3);
    CHECK(s.m.CountLeft() > 0.9f && s.m.CountMs() > 1400);
    CHECK(s.Run(60, kL3) == Do::None && s.m.Now() == State::Count);      // the click still held: nothing more
    CHECK(s.Run(40) == Do::None && s.m.Now() == State::Play && !s.m.Still());
    CHECK(s.m.Frames() > 0);
}
TEST(back_tries_again_as_often_as_he_wants) {
    Sim s;
    s.TakeP(2);
    for (int i = 0; i < 25; ++i) {
        s.Run(100);
        CHECK(s.Tick(kBack) == Do::Retry && s.m.Now() == State::Count && s.m.Player() == 2 && s.m.Tries() == i + 2);
        CHECK(s.Run(kRetryMs / 17 + 3, kBack) == Do::None && s.m.Now() == State::Play);   // held on: no second retry
        s.Tick();
    }
}
TEST(a_stick_click_gives_control_back) {
    for (uint32_t click : {kL3, kR3}) {
        Sim s;
        s.TakeP(1);
        s.Run(50);
        CHECK(s.Tick(click) == Do::End && s.m.Now() == State::Watch && !s.m.Taken() && s.in.frame == s.kept + 1);
        CHECK(s.Run(50, click) == Do::None && s.m.Now() == State::Watch);   // still held: does not take over again
        s.Tick();
        CHECK(s.Tick(kR3) == Do::Take2);                                      // and once more in the same replay
    }
}
TEST(giving_back_works_in_the_countdown) {
    Sim s;
    s.Tick(); s.Tick(kL3); s.Run(5);
    CHECK(s.Tick(kL3) == Do::End && s.m.Now() == State::Watch);
}
TEST(back_does_nothing_in_the_countdown_and_while_watching) {
    Sim s;
    s.Run(3); CHECK(s.Tick(kBack) == Do::None && s.m.Now() == State::Watch);
    s.Tick(); s.Tick(kL3); s.Run(5);
    CHECK(s.Tick(kBack) == Do::None && s.m.Now() == State::Count);
}
TEST(a_ko_plays_out_then_stops_and_offers_a_retry) {
    Sim s;
    s.TakeP(1); s.Run(200);
    s.in.ko = true;
    CHECK(s.Run(kAfterKo - 5) == Do::None && s.m.Now() == State::Play);
    CHECK(s.Run(10) == Do::None && s.m.Now() == State::Over && s.m.Still() && s.m.Reason() == Why::KO);
    CHECK(s.Run(600) == Do::None && s.m.Now() == State::Over);               // nothing on its own
    CHECK(s.Tick(kBack) == Do::Retry && s.m.Now() == State::Count && s.m.Reason() == Why::None);
    s.Run(kRetryMs / 17 + 3);
    CHECK(s.m.Now() == State::Play && s.Run(kAfterKo + 20) == Do::None && s.m.Now() == State::Play);   // the old KO is forgotten
}
TEST(after_it_stopped_a_and_b_answer_too) {
    for (uint32_t b : {kA, kB, kL3}) {
        Sim s;
        s.TakeP(1); s.in.ko = true; s.Run(kAfterKo + 5, kA);                 // he still mashes A when it stops
        CHECK(s.m.Now() == State::Over && s.Run(20, kA) == Do::None);
        s.Tick();
        CHECK(s.Tick(b) == (b == kA ? Do::Retry : Do::End));
    }
}
TEST(after_going_back_one_frame_runs_so_the_picture_shows_the_moment) {        // the game draws nothing new while it stands still
    Sim s;
    s.Tick(); s.Tick(kL3);
    CHECK(s.m.Still());                                                       // the first time the picture is right already
    s.Run(kCountMs / 17 + 3); s.Run(100);
    CHECK(s.Tick(kBack) == Do::Retry && !s.m.Still() && !s.m.HandsOn());
    s.Tick(kA);
    CHECK(s.m.Still() && s.in.frame == s.kept + 1 && !s.m.HandsOn());          // one frame, and none of it his
    s.Run(20);
    CHECK(s.m.Still() && s.in.frame == s.kept + 1);
    s.Run(kRetryMs / 17);
    CHECK(s.m.Now() == State::Play && s.m.HandsOn());
    s.in.ko = true; s.Run(kAfterKo + 5);                                       // stopped after a KO: the same
    CHECK(s.m.Still() && s.Tick(kBack) == Do::Retry && !s.m.Still());
    s.Tick(); CHECK(s.m.Still());
    s.Tick(kL3); CHECK(!s.m.Still());                                          // giving back in the countdown: the replay runs
}
TEST(going_back_does_not_wait_forever_for_that_frame) {
    Sim s;
    s.TakeP(1); s.Run(40); s.Tick(kBack);
    const uint32_t f = s.kept;
    for (int i = 0; i < 6; ++i) { s.in.frame = f; s.Tick(); }
    CHECK(s.m.Still());
}
TEST(retry_beats_the_ko) {
    Sim s;
    s.TakeP(1); s.Run(30);
    s.in.ko = true;
    CHECK(s.Tick(kBack) == Do::Retry && s.m.Now() == State::Count);
    s.TakeP(1);
}
TEST(it_stops_after_ten_seconds) {
    Sim s;
    s.TakeP(2);
    CHECK(kMaxFrames == 600 && s.m.SecondsLeft() > 9.8f);
    CHECK(s.Run(580) == Do::None && s.m.Now() == State::Play && s.m.SecondsLeft() < 0.5f);
    s.Run(30);
    CHECK(s.m.Now() == State::Over && s.m.Reason() == Why::Time);
    CHECK(s.Tick(kBack) == Do::Retry);                                         // every try has its own ten seconds
    s.Run(kRetryMs / 17 + 3);
    CHECK(s.m.Now() == State::Play && s.m.SecondsLeft() > 9.8f);
}
TEST(the_ten_seconds_wait_while_the_match_clock_stands_still) {   // between the health bars, in a clash or a super
    Sim s;
    s.clock = true;
    s.Run(200); s.TakeP(1); s.Run(120);
    const float left = s.m.SecondsLeft();
    s.clock = false; s.Run(500);
    CHECK(s.m.Now() == State::Play && s.m.SecondsLeft() > left - 1.3f);       // the clock has whole seconds only
    s.clock = true; s.Run(300);
    CHECK(s.m.Now() == State::Play && s.m.SecondsLeft() < left - 4.f);
    s.Run(300);
    CHECK(s.m.Now() == State::Over && s.m.Reason() == Why::Time);
    Sim n;                                                                    // a match without a clock: every frame counts
    n.Run(200); n.TakeP(1);
    CHECK(n.Run(kMaxFrames + 10) == Do::None && n.m.Now() == State::Over);
    Sim r;                                                                    // going back moves the clock too: that is not the clock running
    r.clock = true; r.Run(200); r.TakeP(1); r.Run(130); r.Tick(kBack); r.clock = false; r.Run(kRetryMs / 17 + 3); r.Run(700);
    CHECK(r.m.Now() == State::Play);
}
TEST(a_ko_in_the_last_moment_is_shown_as_one) {
    Sim s;
    s.TakeP(1); s.Run(kMaxFrames - 20); s.in.ko = true;
    CHECK(s.Run(40) == Do::None && s.m.Now() == State::Play);
    s.Run(kAfterKo);
    CHECK(s.m.Now() == State::Over && s.m.Reason() == Why::KO);
}
TEST(presses_in_the_pause_menu_are_the_menus) {
    Sim s;
    s.Run(5); s.in.paused = true;
    CHECK(s.Tick(kL3) == Do::None && s.Tick() == Do::None && s.Tick(kR3) == Do::None);
    s.in.paused = false;
    CHECK(s.Run(10, kR3) == Do::None && s.m.Now() == State::Watch);          // held from the menu
    s.TakeP(1); s.Run(10); s.in.paused = true;
    CHECK(s.Tick(kBack) == Do::None && s.Tick() == Do::None && s.m.Now() == State::Play);
}
TEST(a_row_of_the_pause_menu_acts_once_it_is_closed) {
    Sim s;
    s.Run(5); s.in.paused = true; s.in.ask = Ask::Take2;
    CHECK(s.Tick(kA) == Do::None && s.Run(20) == Do::None);
    s.in.paused = false;
    CHECK(s.Tick() == Do::Take2 && s.m.Player() == 2);
    s.Run(kCountMs / 17 + 3); s.Run(30);
    s.in.paused = true; s.in.ask = Ask::Retry; s.Tick(); s.in.paused = false;
    CHECK(s.Tick() == Do::Retry);
    s.Run(kRetryMs / 17 + 3); s.Run(30);
    s.in.paused = true; s.in.ask = Ask::End; s.Tick(); s.in.paused = false;
    CHECK(s.Tick() == Do::End && s.m.Now() == State::Watch);
}
TEST(asks_that_do_not_fit_are_dropped) {
    Sim s;
    s.Run(3); s.in.ask = Ask::Retry; CHECK(s.Tick() == Do::None);
    s.in.ask = Ask::End; CHECK(s.Tick() == Do::None && s.m.Now() == State::Watch);
    s.TakeP(1); s.in.ask = Ask::Take2; CHECK(s.Tick() == Do::None && s.m.Player() == 1);
}
TEST(the_countdown_waits_for_the_pause_menu) {
    Sim s;
    s.Tick(); s.Tick(kL3); s.Run(5);
    const int left = s.m.CountMs();
    s.in.paused = true; s.Run(300);
    CHECK(s.m.Now() == State::Count && s.m.CountMs() == left);
}
TEST(no_takeover_before_the_fight_or_after_it) {
    Sim s;
    s.Run(3); s.in.canTake = false;
    CHECK(s.Tick(kL3) == Do::None && s.m.Now() == State::Watch);
    s.in.canTake = true;
    CHECK(s.Run(5, kL3) == Do::None);                                         // the same press does not count later
}
TEST(taking_over_between_health_bars_waits_for_the_fight) {                       // the replay stops for a few seconds when a bar is gone
    Sim s;
    s.Run(3); s.in.canTake = false; s.in.between = true;
    CHECK(s.Tick(kL3) == Do::None && s.m.Waiting() == 1 && s.m.Now() == State::Watch);
    CHECK(s.Run(120) == Do::None && s.m.Waiting() == 1);
    s.in.between = false; s.in.canTake = true;
    CHECK(s.Tick() == Do::Take1 && s.m.Now() == State::Count);
    Sim o; o.Run(3); o.in.canTake = false; o.in.between = true;
    o.Tick(kR3); o.Tick(); o.Tick(kR3);
    CHECK(!o.m.Waiting());                                                    // the same click again: never mind
}
TEST(the_replay_goes_away) {
    Sim s;
    s.TakeP(1); s.Run(30);
    s.in.replay = false;
    CHECK(s.Tick() == Do::Drop && s.m.Now() == State::Off && !s.m.Taken() && !s.m.Still());
    CHECK(s.Tick(kL3) == Do::None && s.m.Now() == State::Off);
    s.in.replay = true;
    CHECK(s.Tick(kL3) == Do::None && s.m.Now() == State::Watch);             // held since before it started
    Sim w; w.Run(5); w.in.replay = false;
    CHECK(w.Tick() == Do::None && w.m.Now() == State::Off);                   // nothing to drop
}
TEST(a_slow_picture_does_not_eat_the_countdown) {
    Sim s;
    s.Tick(); s.Tick(kL3); s.in.ms += 5000;
    s.Tick();
    CHECK(s.m.Now() == State::Count && s.m.CountMs() > 1300);
}
TEST(no_jump_out_of_a_cutscene) {                                                // the game can restore nothing in the middle of one
    for (uint32_t b : {kBack, kL3}) {
        Sim s;
        s.TakeP(1); s.Run(30); s.in.scene = true; s.Run(100);
        CHECK(!s.m.Leaving() && s.Tick(b) == Do::None && s.m.Leaving() == (b == kBack ? 1 : 2) && s.m.Now() == State::Play);
        CHECK(s.Run(40, b) == Do::None && s.m.Leaving());                         // it runs on: at eight times the speed the film of a super never ends
        s.in.scene = false;
        CHECK(s.Run(kAfterScene - 1) == Do::None && s.m.Leaving());
        CHECK(s.Run(3) == (b == kBack ? Do::Retry : Do::End) && !s.m.Leaving());
    }
}
TEST(after_a_cutscene_it_waits_for_the_fighters_too) {                            // they get their usual look back a little later
    Sim s;
    s.TakeP(1); s.Run(30); s.in.scene = true; s.in.ready = false; s.Run(50); s.Tick(kBack);
    s.in.scene = false;
    CHECK(s.Run(100) == Do::None && s.m.Leaving());
    s.in.ready = true;
    CHECK(s.Run(1) == Do::Retry && !s.m.Leaving());
    Sim n;                                                                     // never the same again: not for ever
    n.TakeP(1); n.Run(30); n.in.ready = false; n.Tick(kBack);
    CHECK(n.m.Leaving() && n.Run(kSettle - 10) == Do::None && n.Run(20) == Do::Retry);
    Sim o;                                                                     // it had stopped: then it has to run on
    o.TakeP(1); o.in.ko = true; o.in.ready = false; o.Run(kAfterKo + 5);
    CHECK(o.m.Now() == State::Over && o.m.Still() && o.Tick(kBack) == Do::None && !o.m.Still() && o.m.Leaving());
    o.in.ready = true;
    CHECK(o.Run(1) == Do::Retry); o.Tick(); CHECK(o.m.Still());
    Sim w;                                                                     // taking over waits as well
    w.Run(5); w.in.ready = false; w.Run(2);
    CHECK(w.Tick(kL3) == Do::None && w.m.Waiting() == 1);
    w.in.ready = true; CHECK(w.Run(1) == Do::Take1);
}
TEST(the_last_press_in_a_cutscene_counts) {
    Sim s;
    s.TakeP(1); s.Run(30); s.in.scene = true; s.Run(10);
    s.Tick(kBack); s.Tick(); s.Tick(kL3); s.Tick();
    s.in.scene = false;
    CHECK(s.Run(10) == Do::End);
}
TEST(taking_over_in_a_cutscene_waits_for_its_end) {
    Sim s;
    s.Run(5); s.in.scene = true; s.Run(20);
    CHECK(s.Tick(kR3) == Do::None && s.m.Now() == State::Watch && s.m.Waiting() == 2 && !s.m.Leaving());
    s.Run(100); s.in.scene = false;
    CHECK(s.Run(10) == Do::Take2 && s.m.Waiting() == 0 && s.m.Player() == 2);
    Sim c;                                                                     // the same click again: never mind
    c.Run(5); c.in.scene = true; c.Run(20); c.Tick(kL3); c.Tick();
    CHECK(c.Tick(kL3) == Do::None && c.m.Waiting() == 0);
    c.in.scene = false; CHECK(c.Run(20) == Do::None && c.m.Now() == State::Watch);
    Sim o;                                                                     // the match ends in it
    o.Run(5); o.in.scene = true; o.Run(20); o.Tick(kL3); o.in.canTake = false; o.in.scene = false;
    CHECK(o.Run(20) == Do::None && o.m.Now() == State::Watch && o.m.Waiting() == 0);
}
TEST(a_cutscene_costs_no_time) {
    Sim s;
    s.TakeP(1); s.Run(100);
    const float left = s.m.SecondsLeft();
    s.in.scene = true; s.Run(900);
    CHECK(s.m.Now() == State::Play && s.m.SecondsLeft() > left - 0.1f);
    s.in.ko = true; s.Run(300);                                                // a super that wins: its end is shown first
    CHECK(s.m.Now() == State::Play);
    s.in.scene = false; s.Run(kAfterKo + 10);
    CHECK(s.m.Now() == State::Over && s.m.Reason() == Why::KO);
}
TEST(what_the_fighter_gets) {
    Hands h;
    CHECK(h.Word(0x4 | 0x20) == 0x24 && h.Word(kStart | kBack | kL3 | kR3 | 0x8) == 0x8);
    h.Menu(0x20);                                                              // A picked the row
    CHECK(h.Word(0x20 | 0x4) == 0x4 && h.Word(0x20) == 0 && h.Word(0) == 0 && h.Word(0x20) == 0x20);
}

int main() {
    RUN(the_stick_clicks_take_a_fighter); RUN(the_countdown_ends_and_he_plays); RUN(back_tries_again_as_often_as_he_wants); RUN(a_stick_click_gives_control_back);
    RUN(giving_back_works_in_the_countdown); RUN(back_does_nothing_in_the_countdown_and_while_watching); RUN(a_ko_plays_out_then_stops_and_offers_a_retry);
    RUN(after_it_stopped_a_and_b_answer_too); RUN(after_going_back_one_frame_runs_so_the_picture_shows_the_moment); RUN(going_back_does_not_wait_forever_for_that_frame);
    RUN(retry_beats_the_ko); RUN(it_stops_after_ten_seconds); RUN(the_ten_seconds_wait_while_the_match_clock_stands_still); RUN(a_ko_in_the_last_moment_is_shown_as_one); RUN(presses_in_the_pause_menu_are_the_menus);
    RUN(a_row_of_the_pause_menu_acts_once_it_is_closed); RUN(asks_that_do_not_fit_are_dropped); RUN(the_countdown_waits_for_the_pause_menu);
    RUN(no_takeover_before_the_fight_or_after_it); RUN(taking_over_between_health_bars_waits_for_the_fight); RUN(the_replay_goes_away); RUN(a_slow_picture_does_not_eat_the_countdown); RUN(no_jump_out_of_a_cutscene); RUN(after_a_cutscene_it_waits_for_the_fighters_too); RUN(the_last_press_in_a_cutscene_counts); RUN(taking_over_in_a_cutscene_waits_for_its_end); RUN(a_cutscene_costs_no_time);
    RUN(what_the_fighter_gets);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
