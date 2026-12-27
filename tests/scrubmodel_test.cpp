// Host-side test of rewind and fast forward (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/scrubmodel_test.cpp src/scrubmodel.cpp -o /tmp/scrub_test && /tmp/scrub_test
#include "scrubmodel.h"
#include <cstdio>
#include <map>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using namespace scrub;

// a replay at 60 pictures a second: a point every kEvery frames; going back lands on a point and one frame runs from there
struct Sim {
    Scrub s;
    Marks m;
    In in;
    Out out;
    uint32_t sceneAt = 0, sceneTo = 0;      // a cutscene from .. to
    uint32_t superAt = 0;                   // a super begins: this is the last but one frame of its picture
    int landed = 0;
    std::map<uint32_t, int> with;           // how many ran on top in the picture that last ran this frame
    explicit Sim(uint32_t frame = 1000) { in.on = true; in.ms = 90000; in.frame = 100; Run((int)(frame - 100)); }
    bool Scene(uint32_t f) const { return sceneAt && f >= sceneAt && f < sceneTo; }
    void Tick(uint32_t held = 0) {
        const bool was = in.scene;
        in.scene = Scene(in.frame);
        if (in.scene && !was) m.Cutscene(in.frame);
        in.held = held; in.oldest = m.Oldest();
        out = s.Step(in);
        in.super = 0;
        in.ms += 17;
        if (in.paused) return;
        if (out.back) {
            const int i = m.Find(out.to);
            if (i < 0) return;
            const uint32_t f = m.Frame(i);
            if (in.frame != f + 1) { m.Pop(i); in.frame = f + 1; ++landed; }
            return;
        }
        for (int i = 0; i <= out.extra; ++i) {
            if (!Scene(in.frame) && (!m.Count() || in.frame >= m.Frame(0) + kEvery)) m.Push(in.frame, true);
            with[in.frame] = out.extra;
            if (superAt && in.frame == superAt) { in.super = superAt; if (out.extra > i + 1) out.extra = i + 1; }
            ++in.frame;
        }
    }
    void Run(int n, uint32_t held = 0) { for (int i = 0; i < n; ++i) Tick(held); }
};

TEST(the_longer_he_holds_the_faster) {
    CHECK(SpeedAfter(0) == 2 && SpeedAfter(699) == 2 && SpeedAfter(700) == 4 && SpeedAfter(1999) == 4 && SpeedAfter(2000) == 8 && SpeedAfter(90000) == 8);
    Sim a;
    a.Tick(kRT); CHECK(a.s.Now() == Dir::Forward && a.s.Speed() == 2 && a.out.extra == 1 && !a.out.back);
    a.Run(700 / 17 + 2, kRT); CHECK(a.out.extra == 3);
    a.Run(1300 / 17 + 2, kRT); CHECK(a.out.extra == 7);
    a.Tick(); CHECK(a.s.Now() == Dir::None && a.s.Speed() == 1 && a.out.extra == 0);
    a.Tick(kRT); CHECK(a.s.Speed() == 2);                       // from the beginning each time
}
TEST(the_fight_runs_backwards_while_lt_is_held) {
    Sim a;
    a.Run(41, kLT);                                             // 0.7 s at 2x
    CHECK(a.s.Now() == Dir::Back && a.out.back && a.in.frame < 1000 - 70 && a.in.frame > 1000 - 100);
    const uint32_t there = a.in.frame;
    a.Run(10);
    CHECK(a.s.Now() == Dir::None && a.in.frame == there + 10);  // plays on from there
    a.Run(20, kLT); CHECK(a.in.frame < there);                  // and again
}
TEST(each_picture_goes_further_back_or_stays) {
    Sim a;
    uint32_t last = a.in.frame;
    for (int i = 0; i < 200; ++i) { a.Tick(kLT); CHECK(a.in.frame <= last); last = a.in.frame; }
    CHECK(a.landed > 60);
}
TEST(it_stops_at_the_first_point) {
    Sim a(300);
    a.Run(400, kLT);
    CHECK(a.s.AtStart() && a.in.frame == a.m.Oldest() + 1);
    const int n = a.landed;
    a.Run(100, kLT); CHECK(a.landed == n);                      // stands there
    a.Run(5); CHECK(!a.s.AtStart() && a.in.frame == a.m.Oldest() + 6);
}
TEST(without_a_point_nothing_happens) {
    Sim a; a.m.Clear(); a.in.scene = false;
    a.in.oldest = kNever; a.in.held = kLT;
    const Out o = a.s.Step(a.in);
    CHECK(!o.back && o.extra == 0);
}
TEST(both_at_once_is_neither) {
    Sim a;
    a.Run(10, kLT | kRT); CHECK(a.s.Now() == Dir::None && a.in.frame == 1010);
    a.Tick(kRT); CHECK(a.s.Now() == Dir::Forward && a.s.Speed() == 2);
}
TEST(what_was_held_in_a_menu_or_a_takeover_has_to_be_let_go) {
    Sim a;
    a.in.paused = true; a.Run(5, kLT); a.in.paused = false;
    a.Run(20, kLT); CHECK(a.s.Now() == Dir::None);
    a.Tick(); a.Tick(kLT); CHECK(a.s.Now() == Dir::Back);
    Sim b;
    b.in.on = false; b.Run(5, kRT); b.in.on = true;             // a meter burn at the end of a takeover
    b.Run(20, kRT); CHECK(b.s.Now() == Dir::None);
    b.Tick(); b.Tick(kRT); CHECK(b.s.Now() == Dir::Forward);
}
TEST(pausing_or_taking_over_ends_it) {
    Sim a;
    a.Run(10, kLT); a.in.paused = true; a.Tick(kLT); CHECK(a.s.Now() == Dir::None && !a.out.back);
    Sim b;
    b.Run(10, kLT); b.in.on = false; b.Tick(kLT); CHECK(b.s.Now() == Dir::None && !b.out.back && !b.s.AtStart());
}
TEST(a_cutscene_is_never_run_faster) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    int in = 0;
    while (a.in.frame < 1450) { a.Tick(kRT); if (a.in.scene) { ++in; CHECK(a.out.extra == 0 && a.s.Now() == Dir::Forward && a.s.Speed() == 1); } }
    CHECK(in > 280);
    a.Tick(kRT); CHECK(a.out.extra > 0);
}
TEST(what_leads_into_a_super_runs_as_ever) {                     // the game prepares its cutscene once per picture: run faster, it begins at another frame
    for (uint32_t at = 1300; at < 1310; ++at) {
        Sim a;
        a.superAt = at; a.sceneAt = at + 1; a.sceneTo = at + 90;
        while (a.in.frame < at + 200) a.Tick(kRT);
        for (uint32_t f = at - 8; f < at + 90; ++f) if (a.with[f]) { CHECK(!"ran faster"); break; }
        CHECK(a.landed == 1 && a.with[at - 30] > 0 && a.out.extra > 0);
    }
    Sim b;                                                      // let go in that very picture
    b.superAt = 1300; b.sceneAt = 1301; b.sceneTo = 1390;
    while (b.in.frame <= 1300) b.Tick(kRT);
    b.Run(120);
    CHECK(b.landed == 1 && b.with[1300] == 0 && b.in.frame > 1380);
    Sim c;                                                      // at normal speed nothing jumps
    c.superAt = 1100; c.sceneAt = 1101; c.sceneTo = 1190; c.Run(300);
    CHECK(c.landed == 0);
    Sim d;                                                      // without a way back it goes on
    d.superAt = 1100; d.sceneAt = 1101; d.sceneTo = 1190;
    for (int i = 0; i < 160; ++i) { d.m.Clear(); d.Tick(kRT); }
    CHECK(d.landed == 0 && d.in.frame > 1200);
}
TEST(coming_from_later_a_cutscene_is_skipped) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    a.Run(500);                                                 // at 1500
    int inside = 0;
    for (int i = 0; i < 160; ++i) { a.Tick(kLT); if (a.Scene(a.in.frame)) ++inside; }
    CHECK(inside == 0 && a.in.frame < 1100);
}
TEST(pressed_in_a_cutscene_it_waits_and_then_goes_to_just_before_it) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    a.Run(200);                                                 // at 1200, in it
    a.Run(3, kLT);
    CHECK(a.s.Waiting() && !a.out.back && a.in.frame == 1203);
    while (a.in.frame < 1399) a.Tick();                         // let go long ago
    CHECK(a.s.Waiting() && a.landed == 0);
    a.Run(12);
    CHECK(!a.s.Waiting() && a.landed == 1 && a.in.frame < 1110 && a.in.frame > 1080);
}
TEST(still_held_after_the_cutscene_it_goes_on_slowly) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    a.Run(200);
    while (a.in.frame < 1399) a.Tick(kLT);
    a.Run(20, kLT);
    CHECK(a.s.Now() == Dir::Back && a.s.Speed() == 2 && a.in.frame < 1100 && a.in.frame > 1040);
}
TEST(fast_forward_takes_back_the_wish) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    a.Run(200); a.Tick(kLT); a.Tick(); a.Tick(kRT);
    CHECK(!a.s.Waiting());
    a.Run(300); CHECK(a.landed == 0);
}
TEST(a_change_of_the_stage_cannot_be_undone) {
    Sim a;
    a.sceneAt = 1100; a.sceneTo = 1400;
    a.Run(200); a.Run(3, kLT);
    a.m.Clear();                                                // the old arena is gone
    a.Run(250); CHECK(!a.s.Waiting() && a.landed == 0 && a.in.frame > 1440);
    a.Run(200, kLT); CHECK(a.s.AtStart() && a.in.frame == a.m.Oldest() + 1 && a.in.frame > 1400);
}
TEST(a_point_right_before_a_cutscene_is_no_place_to_land) {
    Marks m;
    m.Push(100, true); m.Push(104, true); m.Push(108, true);
    m.Cutscene(110);
    CHECK(!m.Lands(0) && m.Lands(1) && m.Find(200) == 1 && m.Oldest() == 100);
}
TEST(finding_a_point) {
    Marks m;
    CHECK(m.Find(50) == -1 && m.Oldest() == kNever);
    for (uint32_t f = 100; f <= 120; f += 4) m.Push(f, true);   // 120 116 112 108 104 100
    CHECK(m.Find(500) == 0 && m.Find(119) == 1 && m.Find(116) == 1 && m.Find(100) == 5 && m.Find(3) == 5);
    m.Spent(1); CHECK(m.Find(119) == 2);
    m.Spent(5); CHECK(m.Find(3) == 4 && m.Oldest() == 104);
    m.Pop(2); CHECK(m.Count() == 4 && m.Frame(0) == 112 && m.Find(500) == 0);
    m.Keep(2); CHECK(m.Count() == 2 && m.Oldest() == 108);
}
TEST(old_points_are_thinned_out) {
    Marks m;
    int data = 0, most = 0;
    for (uint32_t f = 100; f < 100 + 60 * 240; f += kEvery) {   // four minutes
        m.Push(f, true); ++data;
        for (int i; (i = m.Thin()) >= 0; --data) { CHECK(m.Lands(i) && m.Frame(0) - m.Frame(i) > (uint32_t)kDense); m.Spent(i); }
        most = data > most ? data : most;
    }
    CHECK(most < kDense / kEvery + 60 * 240 / kSparse + 20 && m.Count() == 60 * 240 / kEvery);
    uint32_t prev = m.Frame(0);
    for (int i = 1; i < m.Count(); ++i) if (m.Lands(i)) { CHECK(prev - m.Frame(i) <= (uint32_t)kSparse); prev = m.Frame(i); }
    CHECK(m.Oldest() == 100);                                   // the first one stays
}
TEST(the_first_frames_of_a_fight_are_no_place_to_land) {        // the game still sets the fighters up then
    Settled s;
    CHECK(!s.Step(false, 150) && !s.Step(true, 162) && !s.Step(true, 171) && s.Step(true, 172) && s.Step(true, 900));
    CHECK(!s.Step(false, 901) && !s.Step(true, 1100) && s.Step(true, 1100 + kSettle));     // after a cutscene again
    CHECK(s.Step(true, 400));                                  // gone back: only to where it was settled
    CHECK(!s.Step(false, 20) && !s.Step(true, 162));             // the replay starts again
}

int main() {
    RUN(the_longer_he_holds_the_faster); RUN(the_fight_runs_backwards_while_lt_is_held); RUN(each_picture_goes_further_back_or_stays);
    RUN(it_stops_at_the_first_point); RUN(without_a_point_nothing_happens); RUN(both_at_once_is_neither);
    RUN(what_was_held_in_a_menu_or_a_takeover_has_to_be_let_go); RUN(pausing_or_taking_over_ends_it);
    RUN(a_cutscene_is_never_run_faster); RUN(what_leads_into_a_super_runs_as_ever); RUN(coming_from_later_a_cutscene_is_skipped); RUN(pressed_in_a_cutscene_it_waits_and_then_goes_to_just_before_it);
    RUN(still_held_after_the_cutscene_it_goes_on_slowly); RUN(fast_forward_takes_back_the_wish); RUN(a_change_of_the_stage_cannot_be_undone);
    RUN(a_point_right_before_a_cutscene_is_no_place_to_land); RUN(finding_a_point); RUN(old_points_are_thinned_out); RUN(the_first_frames_of_a_fight_are_no_place_to_land);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
