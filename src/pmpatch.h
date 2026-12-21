#pragma once
// The eleven edits that give the practice pause menu a ninth row (FRAME LAB).
// The game keeps MKScript/PauseMenu.mko in memory as one block identical to the file; these functions work on that block.
// Pure code: no game or Windows dependencies (see tests/pmpatch_test.cpp).
#include <cstddef>
#include <cstdint>

namespace pmpatch {
constexpr size_t kBlobSize = 197088;
constexpr int kItemCount = 9;         // practice menu rows once patched
constexpr int kItemPos = 4;           // FRAME LAB's row: right under PRACTICE OPTIONS
extern const uint8_t kHeader[16];     // first 16 bytes of the block, for finding candidates in memory
uint64_t Fnv1a64(const uint8_t* p, size_t n);
bool IsOriginal(const uint8_t* blob);   // the whole block is the known, unmodified version
bool IsPatched(const uint8_t* blob);    // the known version with all edits applied
bool Apply(uint8_t* blob);              // original -> patched; false (and nothing written) from any other state
bool Restore(uint8_t* blob);            // patched -> original; false (and nothing written) from any other state

// The single edits, in the order that is safe to write into the running game (Apply order; Restore is the reverse).
struct EditView { uint32_t off; uint8_t len; const uint8_t* oldBytes; const uint8_t* newBytes; };
int EditCount();
EditView GetEdit(int i);
}
