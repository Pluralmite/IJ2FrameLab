// Host-side test of keeping what the fighters say next (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/spoken_test.cpp src/spoken.cpp -o /tmp/spoken_test && /tmp/spoken_test
#include "spoken.h"
#include <cstdio>
#include <cstring>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using namespace spoken;

struct Fake {
    uint16_t a[4][3] = {{0, 0, 0}, {1, 0, 1}, {2, 1, 0}, {3, 0, 0}}, b[2][3] = {{5, 0, 0}, {6, 0, 1}};
    Pair pairs[2] = {};
    Table table{pairs, 2, 2};
    uint8_t picked[kPicked] = {1}, until[kUntil] = {2}, who[kWho] = {3};
    uint8_t talks[2][kTalk] = {{10}, {20}};
    Talk talk;
    Fake() {
        pairs[0].list[1] = {a, 4, 4}; pairs[1].list[0] = {b, 2, 4};
        Game g; g.table = &table; g.picked = picked; g.until = until; g.who = who;
        g.copy = [](void* to, const void* from) { memcpy(to, from, kTalk); };
        talk.Set(g);
    }
    void Say() { memcpy(picked, pairs[0].list[1].order[pairs[0].next[1]++], 6); until[0] += 7; who[4] ^= 1; }
};

TEST(gone_back_the_same_line_is_next) {
    Fake f; f.Say();
    const Kept k = f.talk.Keep(nullptr);
    uint8_t p[kPicked], u[kUntil], w[kWho]; memcpy(p, f.picked, kPicked); memcpy(u, f.until, kUntil); memcpy(w, f.who, kWho);
    f.Say(); f.Say(); f.pairs[1].next[0] = 1;
    CHECK(f.talk.Put(k) && f.pairs[0].next[1] == 1 && f.pairs[1].next[0] == 0);
    CHECK(!memcmp(p, f.picked, kPicked) && !memcmp(u, f.until, kUntil) && !memcmp(w, f.who, kWho));
}
TEST(shuffled_again_the_old_order_comes_back) {
    Fake f; const Kept k = f.talk.Keep(nullptr);
    for (auto& l : f.a) l[0] = (uint16_t)(3 - l[0]);
    f.pairs[0].next[1] = 0;
    CHECK(f.talk.Put(k) && f.a[0][0] == 0 && f.a[3][0] == 3);
}
TEST(points_share_what_did_not_change) {
    Fake f; const Kept k = f.talk.Keep(nullptr), l = f.talk.Keep(&k); f.Say(); const Kept m = f.talk.Keep(&l);
    CHECK(k.lines && k.lines == l.lines && m.lines != l.lines);
}
TEST(a_talk_written_over_comes_back) {
    Fake f; const Kept k = f.talk.Keep(nullptr);
    f.talk.Swapped(f.talks[0]); f.talks[0][0] = 20;
    const Kept l = f.talk.Keep(&k);
    f.talk.Swapped(f.talks[0]); f.talks[0][0] = 30;
    CHECK(f.talk.Put(l) && f.talks[0][0] == 20);
    CHECK(f.talk.Put(k) && f.talks[0][0] == 10 && f.talks[1][0] == 20);
}
TEST(another_table_is_left_alone) {
    Fake f; const Kept k = f.talk.Keep(nullptr);
    f.pairs[0].list[1].count = 3; f.pairs[0].next[1] = 2; f.picked[0] = 9;
    CHECK(!f.talk.Put(k) && f.pairs[0].next[1] == 2 && f.picked[0] == 9);
    f.pairs[0].list[1].count = 2; f.pairs[1].list[0].count = 4;      // as many lines in all
    CHECK(!f.talk.Put(k) && f.pairs[0].next[1] == 2);
}
TEST(without_a_table_nothing_happens) {
    Fake f; f.table.count = 0; const Kept k = f.talk.Keep(nullptr); CHECK(!k.lines && !f.talk.Put(k));
    f.table.count = 2; f.pairs[0].list[1].order = nullptr; CHECK(!f.talk.Keep(nullptr).lines);
    Talk none; CHECK(!none.Keep(nullptr).lines && !none.Put(k));
}

int main() {
    RUN(gone_back_the_same_line_is_next); RUN(shuffled_again_the_old_order_comes_back); RUN(points_share_what_did_not_change);
    RUN(a_talk_written_over_comes_back); RUN(another_table_is_left_alone); RUN(without_a_table_nothing_happens);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
