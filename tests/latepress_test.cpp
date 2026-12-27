// Host-side test of the extended input buffer's choice of presses (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/latepress_test.cpp src/latepress.cpp -o /tmp/late_test && /tmp/late_test
#include "latepress.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
static const uint16_t A = 0x1000, X = 0x4000;

// frames from..to-1, P1 busy or not; what is pressed again in the last of them
static uint16_t Run(late::Buffer& b, uint64_t from, uint64_t to, bool busy, bool game = false, int window = 6) {
    std::vector<late::Press> d;
    uint16_t again = 0;
    for (uint64_t t = from; t < to; ++t) if (b.Tick(t, busy, game, d)) again |= late::Buffer::Again(d, t, window);
    return again;
}
TEST(a_press_just_too_early_is_repeated) {
    late::Buffer b;
    Run(b, 1, 100, false); Run(b, 100, 126, true);
    b.Add(125, X, false);
    CHECK(Run(b, 126, 130, false) == X);
    CHECK(Run(b, 130, 140, true) == 0 && Run(b, 140, 150, false) == 0);     // once
}
TEST(older_ones_and_the_one_that_started_the_move_are_not) {
    late::Buffer b;
    Run(b, 1, 100, false);
    b.Add(99, A, false);
    Run(b, 100, 120, true);
    b.Add(105, X, false);
    CHECK(Run(b, 120, 125, false) == 0);
}
TEST(not_what_the_game_keeps_itself) {
    late::Buffer b;
    Run(b, 1, 100, false); Run(b, 100, 116, true);
    b.Add(116, X, false);
    Run(b, 117, 120, true, true);
    CHECK(Run(b, 120, 125, false) == 0);
}
TEST(nothing_from_the_fight_before) {           // the frame counter starts again with every load
    late::Buffer b;
    Run(b, 1, 1878, false);
    for (int i = 0; i < 3; ++i) b.Add(1877, A, false);                      // choosing the next fighter, and while it loads
    Run(b, 74, 180, false); Run(b, 180, 186, true);
    CHECK(Run(b, 186, 190, false) == 0);
}
TEST(nothing_from_the_fight_before_while_busy) { // loaded away in the middle of a move
    late::Buffer b;
    Run(b, 1, 500, false); Run(b, 500, 510, true);
    b.Add(509, A, false);
    CHECK(Run(b, 74, 90, false) == 0);
    Run(b, 90, 100, true); b.Add(99, X, false);
    CHECK(Run(b, 100, 101, false) == X);                                     // and it works on in the new one
}
TEST(nothing_from_the_pause_menu) {             // paused in the middle of a move: the counter stands still meanwhile
    late::Buffer b;
    Run(b, 1, 100, false); Run(b, 100, 115, true);
    b.Add(114, A, true); b.Add(114, X, true);
    Run(b, 115, 117, true);
    CHECK(Run(b, 117, 120, false) == 0);
}

int main() {
    RUN(a_press_just_too_early_is_repeated); RUN(older_ones_and_the_one_that_started_the_move_are_not); RUN(not_what_the_game_keeps_itself);
    RUN(nothing_from_the_fight_before); RUN(nothing_from_the_fight_before_while_busy); RUN(nothing_from_the_pause_menu);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
