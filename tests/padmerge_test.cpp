// Host-side test of how the four XInput slots are combined for the mod's own menus:
//   g++ -std=c++17 -Wall -Isrc tests/padmerge_test.cpp src/padmerge.cpp -o /tmp/padmerge_test && /tmp/padmerge_test
#include "padmerge.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using padm::PadSet;
using padm::PadState;

static const uint16_t kA = 0x1000, kB = 0x2000, kDown = 0x0002;
static PadState Btn(uint16_t b) { PadState s{}; s.buttons = b; return s; }

// the reported bug: a hit box in a slot other than the first makes the game's menu react, the mod must see it too
TEST(a_press_on_a_pad_that_is_not_in_the_first_slot_is_seen) {
    for (unsigned slot = 1; slot < 4; ++slot) {
        PadSet p;
        p.Report(0, false, {});          // nothing in the first slot
        p.Report(slot, true, Btn(kA));
        CHECK((p.Get().buttons & kA) != 0);
    }
}
TEST(an_idle_pad_in_the_first_slot_does_not_hide_the_one_in_use) {
    PadSet p;
    p.Report(0, true, Btn(0));
    p.Report(2, true, Btn(kA | kDown));
    CHECK(p.Get().buttons == (kA | kDown));
    p.Report(0, true, Btn(0));           // the idle pad is polled again after the other one
    CHECK(p.Get().buttons == (kA | kDown));
}
TEST(first_slot_still_works_alone) {
    PadSet p;
    p.Report(0, true, Btn(kB));
    CHECK(p.Get().buttons == kB);
    p.Report(0, true, Btn(0));
    CHECK(p.Get().buttons == 0);
}
TEST(buttons_of_all_pads_are_combined) {
    PadSet p;
    p.Report(0, true, Btn(kB));
    p.Report(3, true, Btn(kA));
    CHECK(p.Get().buttons == (kA | kB));
}
TEST(a_pad_that_is_unplugged_while_held_lets_go) {
    PadSet p;
    p.Report(1, true, Btn(kA));
    p.Report(1, false, {});
    CHECK(p.Get().buttons == 0);
}
TEST(the_stick_pushed_furthest_is_used) {
    PadSet p;
    PadState a{}, b{};
    a.lx = 3000; a.ly = -2000;           // resting stick with a little drift
    b.lx = 0; b.ly = 30000;
    p.Report(0, true, a);
    p.Report(1, true, b);
    CHECK(p.Get().lx == 0 && p.Get().ly == 30000);
    b.ly = 0; b.lx = -32768;             // the lowest value must not overflow
    p.Report(1, true, b);
    CHECK(p.Get().lx == -32768 && p.Get().ly == 0);
}
TEST(slots_outside_the_four_are_ignored) {
    PadSet p;
    p.Report(4, true, Btn(kA));
    p.Report(255, true, Btn(kA));
    CHECK(p.Get().buttons == 0);
}
TEST(clear_forgets_everything) {
    PadSet p;
    p.Report(1, true, Btn(kA));
    p.Clear();
    CHECK(p.Get().buttons == 0);
}

TEST(the_right_stick_of_any_pad_counts) {
    PadSet p;
    PadState a{}; a.rs = 2; a.buttons = 0xFFFF; a.lx = -1; a.ly = -1;
    p.Report(2, true, a);
    CHECK(p.Get().rs == 2 && p.Get().buttons == 0xFFFF && p.Get().lx == -1 && p.Get().ly == -1);
    p.Report(2, false, {});
    CHECK(p.Get().rs == 0);
}

int main() {
    RUN(a_press_on_a_pad_that_is_not_in_the_first_slot_is_seen);
    RUN(an_idle_pad_in_the_first_slot_does_not_hide_the_one_in_use);
    RUN(first_slot_still_works_alone);
    RUN(buttons_of_all_pads_are_combined);
    RUN(a_pad_that_is_unplugged_while_held_lets_go);
    RUN(the_stick_pushed_furthest_is_used);
    RUN(slots_outside_the_four_are_ignored);
    RUN(clear_forgets_everything);
    RUN(the_right_stick_of_any_pad_counts);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
