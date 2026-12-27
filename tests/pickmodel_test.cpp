// Host-side test of picking characters and a stage (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/pickmodel_test.cpp src/pickmodel.cpp -o /tmp/pick_test && /tmp/pick_test
#include "pickmodel.h"
#include <cstdio>
#include <cstring>
#include <set>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using namespace pick;

TEST(lists_are_sorted_and_complete) {
    std::set<std::string> ids;
    for (int i = 0; i < kCharCount; ++i) { ids.insert(kChars[i].id); if (i) CHECK(strcmp(kChars[i - 1].name, kChars[i].name) < 0); }
    for (int i = 0; i < kStageCount; ++i) { ids.insert(kStages[i].id); if (i) CHECK(strcmp(kStages[i - 1].name, kStages[i].name) < 0); }
    CHECK((int)ids.size() == kCharCount + kStageCount);
}
TEST(finds_what_the_game_calls_them) {
    CHECK(std::string(kChars[CharIndex("char_blackcanary_mstr")].name) == "BLACK CANARY");
    CHECK(CharIndex("CHAR_Superman_B") == CharIndex("CHAR_Superman_MSTR") && CharIndex("char_supergirl_mstr") != CharIndex("char_superman_mstr"));
    CHECK(CharIndex("") == -1 && CharIndex("char_nobody_mstr") == -1 && CharIndex("xyz") == -1);
    CHECK(std::string(kStages[StageIndex("bgnd_gothamcity")].name) == "GOTHAM CITY" && StageIndex("BGND_Watchtower") == -1 && StageIndex("") == -1);
}
TEST(each_turtle_is_a_cell_of_its_own) {
    const char* id[4] = {"char_leonardo_mstr", "char_michelangelo_mstr", "char_donatello_mstr", "char_raphael_mstr"};
    const char* name[4] = {"LEONARDO", "MICHELANGELO", "DONATELLO", "RAPHAEL"};
    for (int i = 0; i < 4; ++i) {
        const int c = CharIndex(id[i]);
        CHECK(c >= 0 && std::string(kChars[c].name) == name[i]);
        CHECK(TurtleOf(kChars[c].id) == i + 1);                // the game's own order
        CHECK(std::string(GameChar(kChars[c].id)) == "CHAR_TMNT_MSTR");   // one character to the game
    }
    CHECK(CharIndex("CHAR_TMNT_MSTR") == CharIndex("char_leonardo_mstr"));   // no weapon on: the game shows him
    CHECK(TurtleOf("char_batman_mstr") == 0 && TurtleOf("CHAR_TMNT_MSTR") == 0 && TurtleOf("") == 0);
    CHECK(std::string(GameChar("CHAR_Batman_MSTR")) == "CHAR_Batman_MSTR");
}
TEST(a_turtle_wears_a_loadout_of_his_own) {
    const int as_made[4] = {1, 2, 3, 4}, changed[5] = {1, 4, 0, 4, 1};       // whose weapon is in the user's loadouts, 0 = none
    CHECK(LoadoutOf(3, 0, as_made, 4) == 2 && LoadoutOf(1, 0, as_made, 4) == 0);
    CHECK(LoadoutOf(4, 0, changed, 5) == 1 && LoadoutOf(4, 3, changed, 5) == 3);   // the one he wears now, else the first
    CHECK(LoadoutOf(1, 4, changed, 5) == 4 && LoadoutOf(1, 9, changed, 5) == 0 && LoadoutOf(1, -1, changed, 5) == 0);
    CHECK(LoadoutOf(2, 0, changed, 5) == -1 && LoadoutOf(2, 0, changed, 0) == -1);  // none of them is his
}
TEST(p1_then_p2_then_load) {
    Picker p;
    const int canary = CharIndex("char_blackcanary_mstr"), aqua = CharIndex("char_aquaman_mstr"), bat = CharIndex("char_batman_mstr");
    p.OpenChars(canary, aqua, 3);
    CHECK(p.step == Step::P1 && p.cur == canary);              // A keeps him
    CHECK(p.Accept(false, 0) == Result::Moved && p.step == Step::P2 && p.cur == aqua);
    p.Set(bat);
    CHECK(p.Accept(false, 0) == Result::Load);
    CHECK(p.chosen[0] == -1 && p.chosen[1] == bat && p.chosen[2] == -1);   // P1 stays, so does what he wears
}
TEST(x_on_p2_asks_for_the_stage_first) {
    Picker p;
    p.OpenChars(1, 2, 3);
    CHECK(p.Accept(true, 0) == Result::Moved && p.step == Step::P2);       // X on P1 is no more than A
    p.Set(5);
    CHECK(p.Accept(true, 0) == Result::Moved && p.step == Step::Stage && p.cur == 3);
    CHECK(p.Back() == Result::Moved && p.step == Step::P2 && p.cur == 5);  // back to the pick, not to the start
    CHECK(p.Accept(true, 0) == Result::Moved);
    p.Set(7);
    CHECK(p.Accept(false, 0) == Result::Load && p.chosen[1] == 5 && p.chosen[2] == 7);
}
TEST(back_goes_one_step) {
    Picker p;
    p.OpenChars(1, 2, 3);
    p.Set(9); p.Accept(false, 0);
    CHECK(p.Back() == Result::Moved && p.step == Step::P1 && p.cur == 9);
    CHECK(p.Back() == Result::Close);
    p.OpenStages(1, 2, 3);
    CHECK(p.step == Step::Stage && p.cur == 3 && p.Back() == Result::Close);
}
TEST(stage_only_keeps_both_fighters) {
    Picker p;
    p.OpenStages(1, 2, 3);
    p.Move(0, 1);
    CHECK(p.Accept(false, 0) == Result::Load && p.chosen[0] == -1 && p.chosen[1] == -1 && p.chosen[2] == 4);
    p.OpenStages(1, 2, -1);
    CHECK(p.cur == 0 && p.chosen[2] == -1);                    // an unknown stage; nothing left from before
}
TEST(random_is_another_free_stage) {
    Picker p;
    p.OpenStages(1, 2, 3);
    p.lockedStage[0] = true;
    std::set<int> seen;
    for (uint32_t r = 0; r < 200; ++r) { p.OpenStages(1, 2, 3); p.Set(kStageCount); CHECK(p.Accept(false, r * 7919) == Result::Load); seen.insert(p.chosen[2]); }
    CHECK(!seen.count(3) && !seen.count(0) && !seen.count(-1) && (int)seen.size() == kStageCount - 2);
    for (bool& l : p.lockedStage) l = true;
    p.OpenStages(1, 2, 3); p.Set(kStageCount);
    CHECK(p.Accept(false, 1) == Result::None);                 // nothing to choose from
}
TEST(locked_ones_cannot_be_taken) {
    Picker p;
    p.lockedChar[6] = true; p.hiddenChar[7] = true; p.lockedStage[2] = true;
    p.OpenChars(1, 2, 3);
    p.Set(6); CHECK(p.Locked(6) && p.Accept(false, 0) == Result::None && p.step == Step::P1);
    p.Set(7); CHECK(p.Locked(7) && p.Accept(false, 0) == Result::None);
    p.OpenStages(1, 2, 3);
    p.Set(2); CHECK(p.Accept(false, 0) == Result::None);
    p.lockedChar[1] = true;                                    // the fighter that is already there can stay
    p.OpenChars(1, 2, 3); CHECK(p.Accept(false, 0) == Result::Moved);
}
TEST(moving_wraps_and_stays_on_cells) {
    Picker p;
    p.OpenChars(0, 0, 0);
    const int n = p.Count();
    CHECK(n == kCharCount);
    p.Move(-1, 0); CHECK(p.cur == n - 1);
    p.Move(1, 0); CHECK(p.cur == 0);
    p.Set(3); p.Move(0, -1);                                   // the last row is not full: the last cell of that column
    CHECK(p.cur < n && p.cur % kCols == 3 && p.cur + kCols >= n);
    p.Move(0, 1); CHECK(p.cur == 3);
    for (int c = 0; c < kCols; ++c) { p.Set(c); int rows = 0; do { p.Move(0, 1); CHECK(p.cur % kCols == c && p.cur < n); ++rows; } while (p.cur != c && rows < 50); CHECK(rows == (n - c + kCols - 1) / kCols); }
    p.OpenStages(0, 0, 0); p.Move(0, -1); CHECK(p.cur == kStageCount); p.Move(0, 1); CHECK(p.cur == 0);
    CHECK(!p.Move(1, 0) && p.cur == 0);                        // one column
}
TEST(a_character_we_do_not_know) {
    Picker p;
    p.OpenChars(-1, -1, -1);
    CHECK(p.cur == 0);
    CHECK(p.Accept(false, 0) == Result::Moved && p.Accept(false, 0) == Result::Load && p.chosen[0] == 0 && p.chosen[1] == 0);
}

int main() {
    RUN(lists_are_sorted_and_complete); RUN(finds_what_the_game_calls_them); RUN(each_turtle_is_a_cell_of_its_own); RUN(a_turtle_wears_a_loadout_of_his_own); RUN(p1_then_p2_then_load); RUN(x_on_p2_asks_for_the_stage_first); RUN(back_goes_one_step);
    RUN(stage_only_keeps_both_fighters); RUN(random_is_another_free_stage); RUN(locked_ones_cannot_be_taken); RUN(moving_wraps_and_stays_on_cells); RUN(a_character_we_do_not_know);
    printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
