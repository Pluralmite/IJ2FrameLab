// Host-side test of the pause-menu patch table. Needs the user's own MKScript/PauseMenu.mko:
//   g++ -std=c++17 -Isrc tests/pmpatch_test.cpp src/pmpatch.cpp -o /tmp/pmpatch_test && /tmp/pmpatch_test <PauseMenu.mko>
#include "pmpatch.h"
#include <cstdio>
#include <cstring>
#include <vector>

static int g_pass = 0, g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("    FAILED: %s (line %d)\n", #c, __LINE__); ok = false; } } while (0)
#define TEST(name) static void name(const std::vector<uint8_t>& file, bool& ok)
#define RUN(name) do { bool ok = true; name(file, ok); printf("%s %s\n", ok ? "ok  " : "FAIL", #name); ok ? ++g_pass : ++g_fail; } while (0)

TEST(original_is_recognised) {
    CHECK(file.size() == pmpatch::kBlobSize);
    CHECK(memcmp(file.data(), pmpatch::kHeader, 16) == 0);
    CHECK(pmpatch::IsOriginal(file.data()));
    CHECK(!pmpatch::IsPatched(file.data()));
}
TEST(apply_then_patched) {
    std::vector<uint8_t> b = file;
    CHECK(pmpatch::Apply(b.data()));
    CHECK(pmpatch::IsPatched(b.data()));
    CHECK(!pmpatch::IsOriginal(b.data()));
    const uint8_t slot9[8] = {0xf8, 0x0f, 0, 0, 0, 0, 0, 0x48};
    CHECK(memcmp(b.data() + 0xf40, slot9, 8) == 0);                 // ninth slot of the practice menu's item list
    CHECK(memcmp(b.data() + 0x2be28, "FrameLab\0", 10) == 0);       // the item's name
    const uint8_t hash[4] = {0x6c, 0x18, 0x0e, 0x89};
    CHECK(memcmp(b.data() + 0x2d528, hash, 4) == 0);                // callback = the empty script function
    size_t diff = 0;
    for (size_t i = 0; i < b.size(); ++i) diff += b[i] != file[i];
    CHECK(diff > 0 && diff < 64);                                   // a handful of bytes, nothing else
}
TEST(restore_gives_identical_file) {
    std::vector<uint8_t> b = file;
    CHECK(pmpatch::Apply(b.data()));
    CHECK(pmpatch::Restore(b.data()));
    CHECK(b == file);
    CHECK(pmpatch::IsOriginal(b.data()));
}
TEST(refuses_modified_block) {
    std::vector<uint8_t> b = file;
    b[0x20000] ^= 1;                                                // as after a game update
    std::vector<uint8_t> before = b;
    CHECK(!pmpatch::IsOriginal(b.data()));
    CHECK(!pmpatch::Apply(b.data()));
    CHECK(b == before);
    CHECK(!pmpatch::Restore(b.data()));
    CHECK(b == before);
}
TEST(apply_twice_refused) {
    std::vector<uint8_t> b = file;
    CHECK(pmpatch::Apply(b.data()));
    std::vector<uint8_t> once = b;
    CHECK(!pmpatch::Apply(b.data()));
    CHECK(b == once);
}

TEST(write_order_is_safe) {
    // Written one by one into the running game, every intermediate state must still build valid menus.
    auto idx = [](uint32_t off) { for (int i = 0; i < pmpatch::EditCount(); ++i) if (pmpatch::GetEdit(i).off == off) return i; return -1; };
    const int hash = idx(0x2d528), name = idx(0x2be28), firstCount = idx(0xfc0), slotDest = idx(0xf40), menu = idx(0x1140), count9 = idx(0x1178);
    CHECK(hash >= 0 && name >= 0 && firstCount >= 0 && slotDest >= 0 && menu >= 0 && count9 >= 0);
    CHECK(firstCount < slotDest);   // the first menu is told it has seven items before its eighth slot stops being written
    CHECK(menu < count9);           // the second call is pointed at the practice menu before it is told there are nine items
    CHECK(hash < count9 && name < count9);   // the ninth item is harmless before it can appear
    CHECK(count9 == pmpatch::EditCount() - 1);
    std::vector<uint8_t> b = file;  // applying the views one by one gives the same result as Apply
    for (int i = 0; i < pmpatch::EditCount(); ++i) { auto e = pmpatch::GetEdit(i); CHECK(memcmp(b.data() + e.off, e.oldBytes, e.len) == 0); memcpy(b.data() + e.off, e.newBytes, e.len); }
    CHECK(pmpatch::IsPatched(b.data()));
}

TEST(frame_lab_sits_under_practice_options) {
    // The nine writes into the item list after Apply: Movelist, Loadout, AIOptions, PracticeOptions, FrameLab,
    // RecordPlayback, GamepadPreset, PlayerSelect, MainMenu (data offsets of the items, see tools notes).
    std::vector<uint8_t> b = file;
    CHECK(pmpatch::Apply(b.data()));
    auto op = [&](size_t off) { uint32_t v; memcpy(&v, b.data() + off, 4); return v; };
    const uint32_t want[8] = {0x1d0, 0x2d8, 0xc30, 0xc88, 0xe98, 0xce0, 0x6c0, 0xd90};
    for (int i = 0; i < 8; ++i) {
        CHECK(op(0x1018 + 32 * i) == 0xfb8u + 8 * i);   // slot i
        CHECK(op(0x1020 + 32 * i) == want[i]);
    }
    CHECK(op(0xf40) == 0xff8 && op(0xf48) == 0x468);    // ninth slot: MainMenu stays last
    CHECK(pmpatch::kItemPos == 4);
}

int main(int argc, char** argv) {
    if (argc < 2) { printf("skipped: give the path to PauseMenu.mko\n"); return 0; }
    FILE* f = fopen(argv[1], "rb");
    if (!f) { printf("skipped: cannot open %s\n", argv[1]); return 0; }
    std::vector<uint8_t> file(pmpatch::kBlobSize + 16);
    file.resize(fread(file.data(), 1, file.size(), f));
    fclose(f);
    RUN(original_is_recognised); RUN(apply_then_patched); RUN(restore_gives_identical_file); RUN(refuses_modified_block); RUN(apply_twice_refused); RUN(write_order_is_safe); RUN(frame_lab_sits_under_practice_options);
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
