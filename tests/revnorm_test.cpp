// Host-side test of which command names are offered as reversal normals:
//   g++ -std=c++17 -Wall -Isrc tests/revnorm_test.cpp src/revnorm_names.cpp -o /tmp/rn_test && /tmp/rn_test
#include "revnorm.h"
#include <cstdio>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(bool& ok)
#define RUN(name) do { bool ok = true; name(ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)
using revn::IsOfferedNormal;

// names as found in Superman's command table (21 Dec)
TEST(plain_and_directional_normals) {
    for (const char* n : {"SU_ATTACK1", "SU_ATTACK1AWAY", "SU_ATTACK1DOWN", "SU_ATTACK2", "SU_ATTACK2AWAY", "SU_ATTACK2TOWARDS", "SU_ATTACK2DOWN",
                          "SU_ATTACK3", "SU_ATTACK3AWAY", "SU_ATTACK3TOWARDS", "SU_ATTACK3DOWNTOWARDS", "SU_ATTACK3DOWN", "BM_ATTACK1", "HQ_ATTACK2DOWNAWAY"})
        CHECK(IsOfferedNormal(n));
}
TEST(strings_are_not_offered) {
    for (const char* n : {"SU_ATTACK1_1", "SU_ATTACK1_1_2", "SU_ATTACK2AWAY_3", "SU_ATTACK2TOWARDS_1DOWN_3", "SU_Attack2Away_HardComboMB"}) CHECK(!IsOfferedNormal(n));
}
TEST(jump_attacks_and_meter_burn_are_not_offered) {
    for (const char* n : {"SU_AIR_ATTACK1", "SU_AIR_ATTACK3", "SU_ATTACK3AWAYMB", "SU_ATTACK3TOWARDSMB"}) CHECK(!IsOfferedNormal(n));
}
TEST(everything_else_is_not_offered) {
    for (const char* n : {"SU_HeatVision", "SU_Throwforward", "SU_GIMMICK", "SU_SUPERMOVE", "SU_ATTACK1Input", "SU_ATTACK4", "SU_ATTACK", "ATTACK1", "", "SU_", "SU_ATTACK1X"})
        CHECK(!IsOfferedNormal(n));
}

int main() {
    RUN(plain_and_directional_normals);
    RUN(strings_are_not_offered);
    RUN(jump_attacks_and_meter_burn_are_not_offered);
    RUN(everything_else_is_not_offered);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
