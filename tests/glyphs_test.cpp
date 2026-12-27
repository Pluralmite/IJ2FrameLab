// Host-side test of the button symbols and of the recording rows in AI OPTIONS (no game needed):
//   g++ -std=c++17 -Wall -Isrc tests/glyphs_test.cpp src/glyphs.cpp src/aimodel.cpp src/recmix.cpp -o /tmp/glyphs_test && /tmp/glyphs_test
#include "glyphs.h"
#include "aimodel.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using glyph::Family;
using glyph::Button;

// what the game turns its "[A]" into, per device
TEST(family_from_the_games_symbol) {
    CHECK(glyph::FamilyOf("[X360_FK]") == Family::Xbox && glyph::FamilyOf("[A]") == Family::Xbox && glyph::FamilyOf("") == Family::Xbox);
    CHECK(glyph::FamilyOf("[FK]") == Family::PlayStation && glyph::FamilyOf("[PS4_L1]") == Family::PlayStation);
    CHECK(glyph::FamilyOf("[vk0D_INT]") == Family::Keyboard && glyph::FamilyOf("[MouseLeftLR]") == Family::Keyboard);
}
TEST(key_names) {
    CHECK(glyph::KeyLabel("[vk0D_INT]") == "Enter" && glyph::KeyLabel("[vk1B_INT]") == "Esc" && glyph::KeyLabel("[vk4A_INT]") == "J");
    CHECK(glyph::KeyCode("[vk55_INT]") == 0x55 && glyph::KeyCode("[vkBA_INT] / [vk4F_INT]") == 0xBA && !glyph::KeyCode("[LTRIG]") && !glyph::KeyCode("[vkZZ_INT]") && !glyph::KeyCode(""));
    CHECK(glyph::KeyLabel("[vk37_FRA]") == "7" && glyph::KeyLabel("[vk79_INT]") == "F10" && glyph::KeyLabel("[vk62_INT]") == "Num 2");
    CHECK(glyph::KeyLabel("[vk08_GER]") == "Backspace" && glyph::KeyLabel("[vkA0_INT]") == "Shift" && glyph::KeyLabel("[vk26_INT]") == "Up");
    CHECK(glyph::KeyLabel("[vkBC_INT] / [vkBE_INT]") == "," && glyph::KeyLabel("[vkC0_INT]") == "`");
    CHECK(glyph::KeyLabel("[X360_FK]").empty() && glyph::KeyLabel("").empty() && glyph::KeyLabel("[vkZZ_INT]").empty());
}
TEST(button_names_per_family) {
    CHECK(glyph::PadLabel(Family::Xbox, Button::RB) == "RB" && glyph::PadLabel(Family::PlayStation, Button::RB) == "R1");
    CHECK(glyph::PadLabel(Family::Xbox, Button::LB) == "LB" && glyph::PadLabel(Family::PlayStation, Button::LB) == "L1");
    CHECK(glyph::PadLabel(Family::Xbox, Button::Back) == "BACK" && glyph::PadLabel(Family::PlayStation, Button::Back) == "TOUCHPAD");
    CHECK(glyph::PadLabel(Family::Xbox, Button::L3) == "L3" && glyph::PadLabel(Family::PlayStation, Button::R3) == "R3");
    CHECK(glyph::PadLabel(Family::Xbox, Button::A) == "A" && glyph::PadLabel(Family::PlayStation, Button::A) == "CROSS");
}

// ---- the rows
TEST(random_recordings_goes_through_off_and_the_four_modes) {
    aim::Mode m;                                                   // OFF
    const char* want[] = {"ANY TIME", "WAKE-UP", "AFTER BLOCK", "AFTER HIT", "OFF", "ANY TIME"};
    for (const char* w : want) { m = aim::NextMode(m, +1); CHECK(std::string(aim::ModeText(m)) == w); }
    m = aim::Mode(); m = aim::NextMode(m, -1); CHECK(std::string(aim::ModeText(m)) == "AFTER HIT" && m.on);
    m = aim::NextMode(m, +1); CHECK(!m.on && m.when == rmix::When::AfterHit);   // off remembers the last one: the PLAY button brings it back
}
TEST(slot_list_rows) {   // the switch on top, the six slots, then what is set once
    CHECK(aim::kReset == 0 && aim::kSlot1 == 1 && aim::kShow == 7 && aim::kRecBtn == 8 && aim::kPlayBtn == 9 && aim::kListRows == 10);
}
TEST(slot_goes_through_off_rare_normal_often) {
    bool mix = false; rmix::Chance c = rmix::Chance::Normal;
    const char* want[] = {"RARE", "NORMAL", "OFTEN", "OFF", "RARE"};
    for (const char* w : want) { aim::NextSlot(mix, c, +1); CHECK(std::string(aim::SlotText(true, mix, c)) == w); }
    aim::NextSlot(mix, c, -1); CHECK(!mix); aim::NextSlot(mix, c, -1); CHECK(mix && c == rmix::Chance::Often);
    CHECK(std::string(aim::SlotText(false, true, c)) == "EMPTY");
}
TEST(row_names) {
    CHECK(aim::SlotName(0, "F1,3,2") == "SLOT 1  -  F1,3,2" && aim::SlotName(5, "") == "SLOT 6");
    CHECK(aim::PauseUsed({true, rmix::When::Loop}) && !aim::PauseUsed({true, rmix::When::WakeUp}) && !aim::PauseUsed({false, rmix::When::Loop}));
}

int main() {
    RUN(family_from_the_games_symbol); RUN(key_names); RUN(button_names_per_family);
    RUN(random_recordings_goes_through_off_and_the_four_modes); RUN(slot_list_rows); RUN(slot_goes_through_off_rare_normal_often); RUN(row_names);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
