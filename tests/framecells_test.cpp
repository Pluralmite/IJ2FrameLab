// Host-side test of the advanced meter's cell logic:
//   g++ -std=c++17 -Wall -Isrc tests/framecells_test.cpp src/framecells.cpp -o /tmp/fc_test && /tmp/fc_test
#include "framecells.h"
#include <cstdio>
#include <vector>

using fc::Kind;
static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)

struct Step { Kind base; uint32_t flags; };
// feeds the steps through the tracker the way the game does, applying the "those idle frames were knockdown" rewrite
static std::vector<Kind> Feed(const std::vector<Step>& steps, std::vector<int>* backs = nullptr) {
    fc::Tracker t;
    std::vector<Kind> out;
    for (const Step& s : steps) {
        int back = 0;
        Kind k = fc::Next(t, s.base, s.flags, back);
        for (int i = 1; i <= back && i <= (int)out.size(); ++i)
            if (out[out.size() - i] == Kind::Idle) out[out.size() - i] = Kind::Down;
        if (backs) backs->push_back(back);
        out.push_back(k);
    }
    return out;
}
static void Rep(std::vector<Step>& v, Kind base, uint32_t flags, int n) { for (int i = 0; i < n; ++i) v.push_back({base, flags}); }
static int Count(const std::vector<Kind>& v, Kind k) { int n = 0; for (Kind x : v) n += x == k; return n; }

// flags as logged by the mod for a knockdown followed by a wake-up attack (P1 flags line, 21 Dec)
TEST(knockdown_sequence_from_log) {
    std::vector<Step> s;
    Rep(s, Kind::HitStun, 0x4600, 5);
    Rep(s, Kind::HitStun, 0x460D, 23);
    Rep(s, Kind::HitStun, 0x6202, 3);
    Rep(s, Kind::HitStun, 0x2003, 1);
    Rep(s, Kind::Startup, 0x5200, 2);
    std::vector<Kind> k = Feed(s);
    CHECK(Count(k, Kind::HitStun) == 5);
    CHECK(Count(k, Kind::Down) == 23);
    CHECK(Count(k, Kind::GetUp) == 4);
    CHECK(Count(k, Kind::Startup) == 2);
    CHECK(k[4] == Kind::HitStun && k[5] == Kind::Down && k[28] == Kind::GetUp && k[31] == Kind::GetUp && k[32] == Kind::Startup);
}
TEST(short_pause_before_getup) {
    std::vector<int> backs;
    std::vector<Kind> k = Feed({{Kind::HitStun, 0x460D}, {Kind::Idle, 0}, {Kind::Idle, 0}, {Kind::HitStun, 0x6202}}, &backs);
    CHECK(backs[3] == 2);
    CHECK(k[0] == Kind::Down && k[1] == Kind::Down && k[2] == Kind::Down && k[3] == Kind::GetUp);
}
TEST(long_pause_ends_knockdown) {
    std::vector<Step> s = {{Kind::HitStun, 0x460D}};
    Rep(s, Kind::Idle, 0, 4);
    s.push_back({Kind::HitStun, 0x2000});
    std::vector<int> backs;
    std::vector<Kind> k = Feed(s, &backs);
    CHECK(k[1] == Kind::Idle && k[4] == Kind::Idle);
    CHECK(k[5] == Kind::Busy);
    CHECK(backs[5] == 0);
}
TEST(jump_is_movement) {
    std::vector<Kind> k = Feed({{Kind::HitStun, 0x2000}, {Kind::HitStun, 0x2011}, {Kind::HitStun, 0x4600}, {Kind::BlockStun, 0x4A00}, {Kind::BlockStun, 0x4B00}});
    CHECK(k[0] == Kind::Busy && k[1] == Kind::Busy);
    CHECK(k[2] == Kind::HitStun);
    CHECK(k[3] == Kind::BlockStun && k[4] == Kind::BlockStun);
}
TEST(hit_during_getup) {
    std::vector<Kind> k = Feed({{Kind::HitStun, 0x460D}, {Kind::HitStun, 0x6202}, {Kind::HitStun, 0x4600}, {Kind::HitStun, 0x2000}});
    CHECK(k[1] == Kind::GetUp);
    CHECK(k[2] == Kind::HitStun);
    CHECK(k[3] == Kind::Busy);   // the knockdown is over: a jump is a jump again
}
TEST(idle_then_jump_after_getup) {
    std::vector<int> backs;
    std::vector<Kind> k = Feed({{Kind::HitStun, 0x460D}, {Kind::HitStun, 0x6202}, {Kind::Idle, 0}, {Kind::HitStun, 0x2000}}, &backs);
    CHECK(k[1] == Kind::GetUp && k[2] == Kind::Idle && k[3] == Kind::Busy);
    CHECK(backs[3] == 0);
}
// the generic (non-IJ2 / demo) path has no state flags
TEST(plain_states_without_flags) {
    std::vector<Kind> k = Feed({{Kind::Idle, 0}, {Kind::Startup, 0}, {Kind::Active, 0}, {Kind::Recovery, 0}, {Kind::HitStun, 0}, {Kind::BlockStun, 0}, {Kind::None, 0}});
    CHECK(k[0] == Kind::Idle && k[1] == Kind::Startup && k[2] == Kind::Active && k[3] == Kind::Recovery);
    CHECK(k[4] == Kind::HitStun && k[5] == Kind::BlockStun && k[6] == Kind::None);
}
// during a super both fighters read 0x14201 (logged 21 Dec, Superman's super): neither is in hit stun
TEST(cinematic_is_its_own_kind) {
    std::vector<Kind> k = Feed({{Kind::Recovery, 0x5207}, {Kind::HitStun, 0x14201}, {Kind::HitStun, 0x14201}, {Kind::HitStun, 0x460D}, {Kind::HitStun, 0x6202}});
    CHECK(k[0] == Kind::Recovery && k[1] == Kind::Cine && k[2] == Kind::Cine);
    CHECK(k[3] == Kind::Down && k[4] == Kind::GetUp);
}
static std::vector<fc::Cell> Cells(const std::vector<std::pair<Kind, int>>& runs) {
    std::vector<fc::Cell> c;
    for (auto& r : runs) for (int i = 0; i < r.second; ++i) { fc::Cell x; x.kind = r.first; x.frame = (uint32_t)c.size(); c.push_back(x); }
    return c;
}
TEST(runs_and_gaps) {
    std::vector<fc::Cell> c = Cells({{Kind::BlockStun, 5}, {Kind::Idle, 2}, {Kind::BlockStun, 4}, {Kind::Idle, 10}});
    std::vector<fc::Run> r = fc::Runs(c.data(), (int)c.size());
    CHECK(r.size() == 4);
    CHECK(r[0].first == 0 && r[0].count == 5 && r[0].kind == Kind::BlockStun && !r[0].gap);
    CHECK(r[1].first == 5 && r[1].count == 2 && r[1].kind == Kind::Idle && r[1].gap);
    CHECK(r[2].count == 4 && !r[2].gap);
    CHECK(r[3].count == 10 && r[3].kind == Kind::Idle && !r[3].gap);   // free at the end: not a gap
    std::vector<fc::Cell> d = Cells({{Kind::Down, 5}, {Kind::Idle, 2}, {Kind::GetUp, 4}, {Kind::HitStun, 3}, {Kind::Idle, 1}, {Kind::BlockStun, 2}});
    std::vector<fc::Run> q = fc::Runs(d.data(), (int)d.size());
    CHECK(q.size() == 6);
    CHECK(!q[1].gap);            // between the ground and the get-up
    CHECK(q[4].gap);             // hit, one free frame, blocked
    CHECK(fc::Runs(nullptr, 0).empty());
}
TEST(move_start_splits_a_run) {
    std::vector<fc::Cell> c = Cells({{Kind::Startup, 5}});
    c[3].flags = fc::kMoveStart | fc::kChained;
    std::vector<fc::Run> r = fc::Runs(c.data(), (int)c.size());
    CHECK(r.size() == 2);
    CHECK(r[0].count == 3 && r[1].first == 3 && r[1].count == 2);
}

// flags as measured in the game (26 Dec): take-off and flight of every jump. The low four bits are a number, not switches.
TEST(no_jump_is_a_knockdown) {
    std::vector<Step> s;
    for (uint32_t f : {0x200Eu, 0x2009u, 0x2004u, 0x2005u, 0x2006u, 0x2007u}) Rep(s, Kind::HitStun, f, 5);
    std::vector<Kind> k = Feed(s);
    CHECK(Count(k, Kind::Busy) == 30 && Count(k, Kind::Down) == 0 && Count(k, Kind::GetUp) == 0);
}

// every state a defender was seen in after a hit or block (logs of 26 Dec): only the first list is a reaction
TEST(own_movement_is_not_a_reaction) {
    for (uint32_t f : {0x4600u, 0x4610u, 0x460Du, 0x6202u, 0x4A00u, 0x4B01u, 0x14201u}) CHECK(fc::Reacting(f));
    for (uint32_t f : {0x2000u, 0x2001u, 0x100u, 0x101u, 0x2004u, 0x2005u, 0x2006u, 0x2007u, 0x200Eu, 0x2009u, 0x2010u, 0x2011u, 0x5200u, 0u}) CHECK(!fc::Reacting(f));
}

int main() {
    RUN(own_movement_is_not_a_reaction);
    RUN(knockdown_sequence_from_log);
    RUN(no_jump_is_a_knockdown);
    RUN(short_pause_before_getup);
    RUN(long_pause_ends_knockdown);
    RUN(jump_is_movement);
    RUN(hit_during_getup);
    RUN(idle_then_jump_after_getup);
    RUN(plain_states_without_flags);
    RUN(cinematic_is_its_own_kind);
    RUN(runs_and_gaps);
    RUN(move_start_splits_a_run);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
