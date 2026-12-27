// IJ2FrameLab - see resetkeys.h
#include "resetkeys.h"
#include "gameinput.h"
#include "log.h"
#include "memory.h"
#include "resetmodel.h"
#include "revnorm.h"
#include "script.h"
#include "MinHook.h"
#include <atomic>

namespace rkeys {

bool g_enabled = false;

// natives of the game's scripts (their names are not in the game's files; numbers from the scripts)
static const uint32_t kReset = 0xF3B97568;     // (practice info, 0): the practice mode saw RESET pressed
static const uint32_t kLockRow = 0xDC94490A;   // (PRACTICE OPTIONS panel, row, locked)
static const uint32_t kRowValue = 0xD845A19D;  // (PRACTICE OPTIONS panel, row, text)
static const int kPositionRow = 4, kSideRow = 7;   // RESET POSITION, P1 POSITION
static const int kPosition = 0x38, kSide = 0x3C;   // in GPracticeInfo, one byte each
static const int kApplied = -0x13;             // the same options as they were applied last: what CANCEL puts back and ACCEPT compares with

typedef void (*NativeFn)();
static NativeFn o_Reset = nullptr, o_LockRow = nullptr, o_RowValue = nullptr;
static std::atomic<bool> g_ready{false}, g_allowed{false}, g_down{false};
static uint64_t g_greyed = 0;                  // game thread: the panel whose RESET POSITION we have locked

bool Available() { return g_ready; }
static bool On() { return g_enabled && g_allowed && !g_down; }

static bool Read(uintptr_t gpi, resetm::Spot& s) {
    uint8_t p = 0, r = 0;
    if (!gpi || !mem::ReadRaw(gpi + kPosition, &p, 1) || !mem::ReadRaw(gpi + kSide, &r, 1)) return false;
    s.position = (int8_t)p; s.p1Right = r;
    return true;
}
static void Write(uintptr_t gpi, const resetm::Spot& s) {
    for (int copy : {0, kApplied}) {
        mem::Write<uint8_t>(gpi + copy + kPosition, (uint8_t)s.position);
        mem::Write<uint8_t>(gpi + copy + kSide, (uint8_t)s.p1Right);
    }
}

static void h_Reset() {
    const uintptr_t gpi = revn::PracticeInfo();
    resetm::Spot now;
    if (On() && gpi && (uintptr_t)script::Arg(0) == gpi && Read(gpi, now)) {
        uint32_t words[gin::kDevices];
        gin::Words(words);
        const uint32_t held = resetm::Held(words, gin::kDevices);
        const resetm::Spot to = resetm::Next(now, held);
        if (!(to == now)) Write(gpi, to);
        if (to.p1Right != resetm::Usable(now).p1Right) gin::MuteUp();
        static const char* const where[] = {"middle", "left end", "right end"};
        Log("rkeys: reset (held %X): %s, P1 on the %s", held, where[to.position], to.p1Right ? "right" : "left");
    }
    o_Reset();
}
// PRACTICE OPTIONS locks P1 POSITION itself with every full refresh (it has no use while RESET POSITION is CURRENT or SAVED): ours follow that call
static void h_LockRow() {
    const uint64_t panel = script::Arg(0), row = script::Arg(1);
    const bool on = On();
    if ((int)row != kSideRow || (!on && g_greyed != panel)) { o_LockRow(); return; }
    if (on) script::SetArg(2, 1);
    o_LockRow();
    script::SetArg(1, kPositionRow); script::SetArg(2, on);
    o_LockRow();
    script::SetArg(1, row);
    g_greyed = on ? panel : 0;
}
static void h_RowValue() {
    const int row = (int)script::Arg(1);
    if (On() && (row == kPositionRow || row == kSideRow)) script::SetArg(2, (uint64_t)(uintptr_t)(row == kSideRow ? L"RESET + UP" : L"RESET + LEFT/DOWN/RIGHT"));   // the panel makes a copy
    o_RowValue();
}

void Tick(bool offlinePractice) { g_allowed = offlinePractice; }
void GameThread() {
    if (!g_ready || !On()) return;
    const uintptr_t gpi = revn::PracticeInfo();
    resetm::Spot s;
    if (Read(gpi, s) && !(resetm::Usable(s) == s)) Write(gpi, resetm::Usable(s));
}

bool InstallHooks() {
    if (!script::Ready()) return false;
    const struct { uint32_t h; void* to; void** orig; } hooks[] = {{kReset, (void*)h_Reset, (void**)&o_Reset}, {kLockRow, (void*)h_LockRow, (void**)&o_LockRow}, {kRowValue, (void*)h_RowValue, (void**)&o_RowValue}};
    for (auto& x : hooks) if (!script::Native(x.h)) { Log("rkeys: native %08X not found - no reset shortcuts", x.h); return false; }
    for (auto& x : hooks) if (MH_CreateHook((void*)script::Native(x.h), x.to, x.orig) != MH_OK) { Log("rkeys: hook on %08X failed", x.h); return false; }
    for (auto& x : hooks) MH_EnableHook((void*)script::Native(x.h));
    g_ready = true;
    Log("rkeys: ready");
    return true;
}
void Shutdown() { g_down = true; }

}
