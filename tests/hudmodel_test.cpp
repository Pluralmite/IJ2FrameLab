// Host-side test of what the frame data displays show:
//   g++ -std=c++17 -Wall -Isrc tests/hudmodel_test.cpp src/hudmodel.cpp src/framecells.cpp -o /tmp/hm_test && /tmp/hm_test
#include "hudmodel.h"
#include <cstdio>
#include <cmath>

using namespace hudm;
using fc::Kind;
static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)

static void Put(PlayerMeter& m, Kind k, int n) { for (int i = 0; i < n; ++i) { fc::Cell c; c.kind = k; c.frame = m.cells.empty() ? 1000 : m.cells.back().frame + 1; m.cells.push_back(c); } }
static bool Near(float a, float b) { return std::fabs(a - b) < 0.6f; }

// ---- place
TEST(bars_follow_the_health_bars) {
    CHECK(Near(BarY(0, 118), 47) && Near(BarY(0, 900), 84));      // P1's falls towards the middle
    CHECK(Near(BarY(1, 1022), 84) && Near(BarY(1, 1804), 47));    // P2's rises away from it
    for (float d : {0.f, 100.f, 400.f}) CHECK(Near(BarY(0, 900 - d), BarY(1, 1022 + d)));   // mirror images
}
TEST(screen_shapes) {
    Fit f = FitScreen(1920, 1080); CHECK(f.s == 1 && f.ox == 0 && f.oy == 0);
    f = FitScreen(3840, 2160); CHECK(f.s == 2 && f.ox == 0 && f.oy == 0);
    f = FitScreen(3440, 1440); CHECK(Near(f.s * 1000, 1333.3f) && Near(f.ox, 440) && Near(f.oy, 0));   // ultrawide: centred
    f = FitScreen(1920, 1200); CHECK(f.s == 1 && Near(f.ox, 0) && Near(f.oy, 60));                      // 16:10
}

// ---- timeline
TEST(long_exchanges_go_to_half_width) {
    PlayerMeter a, b;
    Put(a, Kind::Recovery, 100); Put(b, Kind::HitStun, 100);
    Timeline t = TimelineFor(a, b); CHECK(!t.dense && t.cells == 120 && t.shown == 100);
    Put(a, Kind::Idle, 40); Put(b, Kind::Idle, 40);                  // the free frames at the end may run off
    t = TimelineFor(a, b); CHECK(!t.dense && t.shown == 120);
    PlayerMeter c, d; Put(c, Kind::Recovery, 138); Put(d, Kind::HitStun, 138);
    t = TimelineFor(c, d); CHECK(t.dense && t.cells == 240 && t.shown == 138);
}
TEST(only_a_fighter_with_a_move_has_numbers) {
    PlayerMeter a, b;
    Put(a, Kind::Startup, 6); Put(a, Kind::Active, 3); Put(b, Kind::Idle, 6); Put(b, Kind::HitStun, 3);
    CHECK(Attacked(a, 9) && !Attacked(b, 9));
    PlayerMeter j; Put(j, Kind::Busy, 9); CHECK(!Attacked(j, 9));    // walking or jumping is not a move
    CHECK(!Attacked(a, 0));
}

// ---- numbers: Black Canary 1,1,2 on hit as measured in the game (26 Dec)
static PlayerMeter Canary() {
    PlayerMeter m;
    m.last.valid = true; m.last.startup = 12; m.last.active = 3; m.last.hitOn = 1; m.last.recovery = 25; m.last.total = 37;
    m.last.off = true; m.last.offStartup = 11; m.last.offActive = 3; m.last.offRecovery = 21; m.last.offHit = 17; m.last.offBlock = -2; m.last.offCancel = 24;
    m.hitValid = true; m.hitAdv = 17;
    return m;
}
TEST(numbers_of_a_finished_move) {
    Numbers n = NumbersFor(Canary());
    CHECK(n.v[StartUp] == "11" && n.v[Active] == "1/3" && n.v[Recovery] == "26" && n.v[Total] == "37");
    CHECK(n.v[OnHit] == "+17" && n.tone[OnHit] == Tone::Good && n.v[OnBlock] == "-" && n.v[Cancel] == "-");
    CHECK(n.list && !n.differs && n.l[StartUp] == "11" && n.l[Active] == "3" && n.l[Recovery] == "21" && n.l[Total].empty());
    CHECK(n.l[OnHit] == "+17" && n.l[OnBlock] == "-2" && n.l[Cancel] == "+24");
}
TEST(whiff_shows_the_whole_active_window) {
    PlayerMeter m = Canary(); m.last.hitOn = 0; m.hitValid = false;
    CHECK(NumbersFor(m).v[Active] == "3" && NumbersFor(m).v[OnHit] == "-");
}
TEST(numbers_while_a_move_runs) {
    PlayerMeter m = Canary(); m.inMove = true; m.seenActive = false; m.moveFrames = 5;
    Numbers n = NumbersFor(m);
    CHECK(n.v[StartUp] == "5" && n.tone[StartUp] == Tone::Live && n.v[Active] == "-" && n.v[Recovery] == "-" && n.v[Total] == "5");
}
TEST(advantage_tones_and_kinds) {
    PlayerMeter m = Canary(); m.hitKD = true; CHECK(NumbersFor(m).v[OnHit] == "+17 KD");
    m = Canary(); m.hitValid = false; m.blockValid = true; m.blockAdv = -2;
    CHECK(NumbersFor(m).v[OnBlock] == "-2" && NumbersFor(m).tone[OnBlock] == Tone::Bad && NumbersFor(m).v[OnHit] == "-");
    m.blockAdv = 0; CHECK(NumbersFor(m).v[OnBlock] == "+0" && NumbersFor(m).tone[OnBlock] == Tone::Plain);
    m.liveCell = 1; m.liveAdv = 4; CHECK(NumbersFor(m).v[OnBlock] == "+4" && NumbersFor(m).tone[OnBlock] == Tone::Live);
    m = Canary(); m.cancelUnknown = true; CHECK(NumbersFor(m).v[Cancel] == "?" && NumbersFor(m).tone[Cancel] == Tone::Dim);
    m = Canary(); m.last.offCancel = 0; m.last.offMismatch = true; CHECK(NumbersFor(m).l[Cancel] == "N/A" && NumbersFor(m).differs);
    CHECK(!NumbersFor(PlayerMeter()).list && NumbersFor(PlayerMeter()).v[StartUp] == "-");
}

// ---- advantage. The exchange: frames 1000..1080, P1 free from 1064, P2 from 1081
static GameState Exchange() {
    GameState g;
    Put(g.meter[0], Kind::Startup, 6); Put(g.meter[0], Kind::Active, 3); Put(g.meter[0], Kind::Recovery, 55); Put(g.meter[0], Kind::Idle, 17);
    Put(g.meter[1], Kind::Idle, 6); Put(g.meter[1], Kind::HitStun, 75);
    return g;
}
static void Report(GameState& g, int attacker, int value, uint64_t attackerFree, bool blocked = false, bool kd = false) {
    g.adv.seq++; g.adv.attacker = attacker; g.adv.value = value; g.adv.attackerFree = attackerFree; g.adv.blocked = blocked; g.adv.kd = kd; g.adv.frame = attackerFree + (value > 0 ? value : 0);
}
TEST(lead_is_as_long_as_the_number) {
    GameState g = Exchange(); Report(g, 0, 17, 1064);
    Lead l = LeadFor(g, 81); CHECK(l.row == 1 && l.first == 64 && l.count == 17 && !l.live);
    Centre c = CentreFor(g, 81); CHECK(c.show && !c.live && c.value == 17 && c.first == 0 && !c.blocked);
}
TEST(a_negative_lead_is_on_the_attackers_bar) {
    GameState g; Put(g.meter[0], Kind::Recovery, 40); Put(g.meter[1], Kind::BlockStun, 34); Put(g.meter[1], Kind::Idle, 6);
    Report(g, 0, -6, 1040, true);
    Lead l = LeadFor(g, 40); CHECK(l.row == 0 && l.first == 34 && l.count == 6);
    Centre c = CentreFor(g, 40); CHECK(c.show && c.value == -6 && c.first == 1 && c.blocked);
}
TEST(even_has_no_lead_and_no_arrow) {
    GameState g = Exchange(); Report(g, 0, 0, 1064);
    CHECK(LeadFor(g, 81).row == -1 && CentreFor(g, 81).show && CentreFor(g, 81).first == -1);
}
TEST(a_player_two_hit_points_the_other_way) {
    GameState g = Exchange(); std::swap(g.meter[0], g.meter[1]); Report(g, 1, 17, 1064);
    CHECK(LeadFor(g, 81).row == 0 && CentreFor(g, 81).first == 1);
}
TEST(an_older_exchange_shows_no_advantage) {
    GameState g = Exchange(); Report(g, 0, 17, 700);        // reported before this timeline began
    CHECK(LeadFor(g, 81).row == -1 && !CentreFor(g, 81).show);
    CHECK(!CentreFor(GameState(), 0).show);
}
TEST(lead_is_cut_at_the_end_of_the_bar) {
    GameState g = Exchange(); Report(g, 0, 17, 1064);
    Lead l = LeadFor(g, 70); CHECK(l.row == 1 && l.first == 64 && l.count == 6);
    CHECK(LeadFor(g, 60).row == -1);
}
TEST(counting_grows_with_each_frame) {
    GameState g = Exchange(); g.meter[1].cells.resize(70); g.meter[0].cells.resize(70);
    g.meter[0].liveCell = 0; g.meter[0].liveAdv = 6;        // free since 1064, now 1069
    Lead l = LeadFor(g, 70); CHECK(l.row == 1 && l.first == 64 && l.count == 6 && l.live);
    Centre c = CentreFor(g, 70); CHECK(c.show && c.live && c.value == 6 && c.first == 0 && !c.blocked);
}

TEST(names_for_the_screen) {
    CHECK(ScreenName("B1,1,U3") == "B1,1,U3" && ScreenName("DB2") == "DB2" && ScreenName("") == "" && ScreenName("J1") == "J1");
    CHECK(ScreenName("BC_GimmickCanaryCry") == "CANARY CRY" && ScreenName("AQ_MultiStab") == "MULTI STAB" && ScreenName("TridentThrowMB") == "TRIDENT THROW MB");
}

int main() {
    RUN(bars_follow_the_health_bars); RUN(screen_shapes); RUN(long_exchanges_go_to_half_width); RUN(only_a_fighter_with_a_move_has_numbers);
    RUN(numbers_of_a_finished_move); RUN(whiff_shows_the_whole_active_window); RUN(numbers_while_a_move_runs); RUN(advantage_tones_and_kinds);
    RUN(lead_is_as_long_as_the_number); RUN(a_negative_lead_is_on_the_attackers_bar); RUN(even_has_no_lead_and_no_arrow); RUN(a_player_two_hit_points_the_other_way);
    RUN(an_older_exchange_shows_no_advantage); RUN(lead_is_cut_at_the_end_of_the_bar); RUN(counting_grows_with_each_frame);
    RUN(names_for_the_screen);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
