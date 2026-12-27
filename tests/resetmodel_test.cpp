// Host-side test of the reset shortcuts (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/resetmodel_test.cpp src/resetmodel.cpp src/recmix.cpp -o /tmp/reset_test && /tmp/reset_test
#include "resetmodel.h"
#include "recmix.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using namespace resetm;
using namespace rmix;

TEST(left_down_right_choose_the_place) {
    for (int p1 : {0, 1}) for (int from : {(int)Centre, (int)LeftEnd, (int)RightEnd}) {
        CHECK((Next({from, p1}, kBack | kLeft) == Spot{LeftEnd, p1}));        // the sides stay
        CHECK((Next({from, p1}, kBack | kDown) == Spot{Centre, p1}));
        CHECK((Next({from, p1}, kBack | kRight) == Spot{RightEnd, p1}));
    }
}
TEST(up_swaps_the_fighters_where_they_are_reset) {
    CHECK((Next({LeftEnd, 0}, kBack | kUp) == Spot{LeftEnd, 1}));
    CHECK((Next({LeftEnd, 1}, kBack | kUp) == Spot{LeftEnd, 0}));             // and back
    CHECK((Next({Centre, 0}, kBack | kUp) == Spot{Centre, 1}));
}
TEST(reset_alone_goes_to_the_last_place) {
    CHECK((Next({RightEnd, 1}, kBack) == Spot{RightEnd, 1}) && (Next({Centre, 0}, 0) == Spot{Centre, 0}));
}
TEST(diagonals_are_left_and_right) {             // blocking low, or rolling over the stick; the game adds a bit per diagonal
    CHECK((Next({Centre, 0}, kBack | kDown | kLeft | kDL) == Spot{LeftEnd, 0}) && (Next({Centre, 0}, kDR) == Spot{RightEnd, 0}));
    CHECK((Next({Centre, 0}, kUR) == Spot{RightEnd, 0}) && (Next({Centre, 0}, kUp | kLeft) == Spot{LeftEnd, 0}));
    CHECK((Next({RightEnd, 0}, kLeft | kRight) == Spot{RightEnd, 0}));        // both at once: neither
    CHECK((Next({RightEnd, 0}, kLeft | kRight | kDown) == Spot{Centre, 0}));
}
TEST(attack_buttons_do_not_matter) { CHECK((Next({Centre, 1}, 0xF0F0 | kBack) == Spot{Centre, 1})); }
TEST(only_the_device_that_pressed_reset) {
    const uint32_t a[4] = {kBack | kLeft, 0, kRight, 0};
    CHECK(Held(a, 4) == (kBack | kLeft));                                      // the other pad walks right
    const uint32_t own[4] = {kBack, 0, kLeft, 0};                              // RESET BETWEEN RECORDINGS presses it for the user: BACK and nothing else
    CHECK((Next({Centre, 0}, Held(own, 4)) == Spot{Centre, 0}));
    const uint32_t start[2] = {kStart | kDown, kUp};                           // the game takes a double START for a reset too
    CHECK(Held(start, 2) == (kStart | kDown));
    const uint32_t none[2] = {kLeft, 0};
    CHECK(Held(none, 2) == 0);
}
TEST(up_let_go) {
    CHECK(WithoutUp(kUp | kBack) == kBack && WithoutUp(kUR | kStart | 0x20) == (kRight | kStart | 0x20) && WithoutUp(kUL) == kLeft);
    CHECK(WithoutUp(kUp | kLeft | kUL) == kLeft && WithoutUp(kDL | 0x40) == (kDL | 0x40) && WithoutUp(kDown) == kDown && WithoutUp(0) == 0);
}
TEST(other_choices_become_the_middle) {          // CURRENT and SAVED POSITION: their row is grey, nobody could leave them
    for (int p : {(int)InPlace, (int)Saved, (int)UpdateSaved, 77, -1}) {
        CHECK((Usable({p, 1}) == Spot{Centre, 1}));
        CHECK((Next({p, 0}, kUp) == Spot{Centre, 1}) && (Next({p, 0}, kLeft) == Spot{LeftEnd, 0}));
    }
    CHECK((Usable({RightEnd, 1}) == Spot{RightEnd, 1}) && (Usable({Centre, 9}) == Spot{Centre, 1}));
}

int main() {
    RUN(left_down_right_choose_the_place); RUN(up_swaps_the_fighters_where_they_are_reset); RUN(reset_alone_goes_to_the_last_place); RUN(diagonals_are_left_and_right);
    RUN(attack_buttons_do_not_matter); RUN(only_the_device_that_pressed_reset); RUN(up_let_go); RUN(other_choices_become_the_middle);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
