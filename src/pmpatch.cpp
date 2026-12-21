#include "pmpatch.h"
#include <cstring>

// How the edits work (script start-up code of PauseMenu.mko, function __global__):
// the practice menu's item list has room for eight items and is followed directly by the menu itself, so a ninth cannot
// be added in place. The memory of the spectator-practice menu (an eight-slot list plus its menu, never used offline) is
// reused as a nine-slot list: the instructions that used to fill the spectator list now write the eight practice items,
// the one that wrote the practice menu's eighth slot (MainMenu) writes the ninth, and the second "initialise menu" call is
// pointed at the practice menu with a count of nine. The extra item is the one the spectator menu used ("ToTheater"),
// renamed "FrameLab" and given the hash of an empty script function as its callback; it goes into the fifth slot, right
// under PracticeOptions, and the items after it move down one.
namespace pmpatch {

const uint8_t kHeader[16] = {0x01, 0x00, 0x00, 0x00, 0xe5, 0x13, 0x11, 0xdc, 0x6e, 0x00, 0x00, 0x00, 0x75, 0x00, 0x00, 0x00};
static const uint64_t kOriginalHash = 0x4de7a17266fa39e3ULL;   // FNV-1a 64 of the shipped file (Steam build of Dec 2026)
static const uint64_t kPatchedHash = 0x482d1113de55bc3bULL;

struct Edit { uint32_t off; uint8_t len; uint8_t oldB[10]; uint8_t newB[10]; };
// Order matters when the edits are written into the running game one by one: after every single write the script must
// still build valid menus (item made harmless first, counts lowered before a slot is taken away, the menu operand
// changed before the count becomes nine). Apply goes top to bottom, Restore bottom to top.
static const Edit kEdits[] = {
    {0x2d528, 4, {0xf2, 0x47, 0x88, 0xfa}, {0x6c, 0x18, 0x0e, 0x89}},   // callback hash
    {0x2be28, 10, {0x54, 0x6f, 0x54, 0x68, 0x65, 0x61, 0x74, 0x65, 0x72, 0x00}, {0x46, 0x72, 0x61, 0x6d, 0x65, 0x4c, 0x61, 0x62, 0x00, 0x00}},   // name string
    {0x00fc0, 8, {0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},   // first count
    {0x00f40, 8, {0x80, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0xf8, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // slot9 dest (its item stays MainMenu)
    {0x010a0, 8, {0xe0, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0x98, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // A[4] src: FrameLab
    {0x010c0, 8, {0x90, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0xe0, 0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // A[5] src: RecordPlayback
    {0x010e0, 8, {0x30, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0xc0, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // A[6] src: GamepadPreset
    {0x01100, 8, {0x98, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0x90, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // A[7] src: PlayerSelect
    {0x01168, 8, {0x09, 0x13, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0xf9, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},   // name
    {0x01140, 8, {0xf8, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}, {0x88, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48}},   // menu
    {0x01178, 8, {0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, {0x09, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}},   // count
};

uint64_t Fnv1a64(const uint8_t* p, size_t n) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 0x100000001b3ULL; }
    return h;
}
bool IsOriginal(const uint8_t* blob) { return Fnv1a64(blob, kBlobSize) == kOriginalHash; }
bool IsPatched(const uint8_t* blob) { return Fnv1a64(blob, kBlobSize) == kPatchedHash; }
static const int kEditCount = (int)(sizeof(kEdits) / sizeof(kEdits[0]));
int EditCount() { return kEditCount; }
EditView GetEdit(int i) { const Edit& e = kEdits[i]; return {e.off, e.len, e.oldB, e.newB}; }
bool Apply(uint8_t* blob) {
    if (!IsOriginal(blob)) return false;
    for (int i = 0; i < kEditCount; ++i) memcpy(blob + kEdits[i].off, kEdits[i].newB, kEdits[i].len);
    return true;
}
bool Restore(uint8_t* blob) {
    if (!IsPatched(blob)) return false;
    for (int i = kEditCount - 1; i >= 0; --i) memcpy(blob + kEdits[i].off, kEdits[i].oldB, kEdits[i].len);
    return true;
}
}
