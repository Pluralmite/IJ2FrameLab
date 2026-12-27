// IJ2FrameLab - see quickload.h
#include "quickload.h"
#include "dummyrec.h"
#include "ij2.h"
#include "log.h"
#include "memory.h"
#include "pausemenu.h"
#include "pickmodel.h"
#include "playerselect.h"
#include "replay.h"
#include "revnorm.h"
#include "script.h"
#include "MinHook.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <windows.h>

namespace ql {
using script::Hash;

// natives (their names are not in the game's files; numbers from the scripts)
static const uint32_t kRunItem = 0x3F005BD7;      // (function): the pause menu starts the row that A was pressed on
static const uint32_t kLaunch = 0x63742023;       // (script file, function): the next mode
static const uint32_t kSetMatch = 0xE92BE23F;     // (game info, stage, p1, p2, skin1, skin2, level1, level2, 0, 0, 0, 0)
static const uint32_t kSetArea = 0xFB05506E;      // (game info, start area or null)
static const uint32_t kLoadoutUser = 0x1588B091, kDefaultLoadout = 0x07EDB0E7, kGetLoadout = 0xF3F43BCC, kSetLoadout = 0x9809A4C1, kLevel = 0x18DA30C1;
static const uint32_t kLoadoutCount = 0x7E3091FB; // (user, controller, character)
static const uint32_t kSkinOf = 0x34782586, kLevelOf = 0xB3066159;   // (player info)
static const uint32_t kPalettes = 0xFCD352FB, kUserOf = 0x63027873;   // (player info): null for the AI
static const uint32_t kAiDefaults = 0x53534856;   // (AI options of one fighter): the practice mode clears them when it starts
static const uint32_t kStarted = 0x5FCEB5D3;      // (practice info): the last thing the practice mode does before the fight runs
static const uint32_t kAreaNow = 0x90AE7D88;      // (practice info): notes the area of the stage
static const uint32_t kWakeUpList = 0xF7240E9B, kReversalList = 0x645683F0;   // (practice info): the dummy's moves for AI OPTIONS, else made when that opens
static const uint32_t kShowMoves = 0x8FA69A36, kHideMoves = 0x6144CFFC;   // (move list screen): MOVE HIGHLIGHTS, when the cursor gets to or leaves the first row of a menu
static const uint32_t kMouseBack = 0xFDE6D43E;    // (): the right mouse button, in menus

typedef void (*NativeFn)();
static NativeFn o_RunItem = nullptr, o_Launch = nullptr, o_AiDefaults = nullptr, o_MouseBack = nullptr, o_ShowMoves = nullptr, o_HideMoves = nullptr, o_Started = nullptr;
static uintptr_t g_world = 0;                      // -> the running stage: +30 -> +A0 name of the area
static std::atomic<bool> g_ready{false}, g_allowed{false}, g_paused{false}, g_accept{false}, g_down{false};
enum class Phase { Idle, Asked, Leaving, Loading };
static std::atomic<Phase> g_phase{Phase::Idle};
static std::mutex g_mtx;
static Request g_req;                             // guarded by g_mtx
static ULONGLONG g_since = 0;

// ---- what the user has set in PRACTICE OPTIONS and AI OPTIONS. Leaving the fight and starting the practice mode reset both.
// GPracticeInfo: +20 defaults of PRACTICE OPTIONS, +33 PRACTICE OPTIONS (13h bytes each), +14C "keep them" (what the game sets when it starts the
// practice mode again for another loadout: it then applies what differs from the defaults and puts the fighters at RESET POSITION),
// +48 and +88 AI OPTIONS per fighter: +4 enemy type, +5..+12 the rest, +D reversal attack, +F wake-up attack
static const int kDefaults = 0x20, kPractice = 0x33, kPracticeLen = 0x13, kKeep = 0x14C;
enum { oArea = 8, oC = 12, oLoadout = 15, oPower = 17 };   // in PRACTICE OPTIONS; loadout and character power: one per fighter
static const int kAi = 0x48, kAiStride = 0x40, kAiFrom = 5, kAiLen = 14, kReversal = 0x0D, kWakeUp = 0x0F;
static struct { bool valid = false, sameDummy = false; uint8_t defaults[kPracticeLen], practice[kPracticeLen], ai[2][kAiLen]; int enemy = 0; bool random = false; } g_kept;   // game thread
static std::atomic<int> g_choices{0};             // the attacks chosen: they are put back once the new fight has its list of them

bool Available() { return g_ready; }
bool Busy() { return g_phase != Phase::Idle; }

static std::string Str(uintptr_t p, size_t most = 64) {
    char b[65] = {};
    if (!p) return "";
    for (size_t i = 0; i < most; ++i) if (!mem::ReadRaw(p + i, b + i, 1) || !b[i]) break;
    return b;
}
std::string CharName(int player) { const uintptr_t i = ij2::GetInfo(player); return i ? ij2::CharName(i) : ""; }
std::string StageName() {
    const uintptr_t gi = ij2::GameInfo(), w = gi ? mem::ReadOr<uintptr_t>(gi + 0x30, 0) : 0;
    return w ? Str(mem::ReadOr<uintptr_t>(w + 8, 0)) : "";
}

bool Start(const Request& r) {
    if (!g_ready || !g_allowed || !g_paused || g_down || Busy()) return false;
    { std::lock_guard<std::mutex> l(g_mtx); g_req = r; }
    g_since = GetTickCount64();
    g_phase = Phase::Asked;
    g_accept = true;
    return true;
}
bool PressAccept() { return g_accept.exchange(false) || psel::BackPending(); }
bool TakeBack() { return g_ready && !g_down && psel::GoBack(); }

static std::string AreaName() {                    // "GTM_Street"
    const uintptr_t w = g_world ? mem::ReadOr<uintptr_t>(g_world, 0) : 0, st = w ? mem::ReadOr<uintptr_t>(w + 0x30, 0) : 0;
    return st ? Str(mem::ReadOr<uintptr_t>(st + 0xA0, 0)) : "";
}

static uint64_t P(const char* s) { return (uint64_t)(uintptr_t)s; }

static void KeepOptions() {
    const uintptr_t gpi = revn::PracticeInfo();
    g_kept.valid = gpi && mem::ReadRaw(gpi + kPractice, g_kept.practice, kPracticeLen) && mem::ReadRaw(gpi + kDefaults, g_kept.defaults, kPracticeLen);
    for (int i = 0; i < 2 && g_kept.valid; ++i) g_kept.valid = mem::ReadRaw(gpi + kAi + i * kAiStride + kAiFrom, g_kept.ai[i], kAiLen);
    g_kept.enemy = drec::EnemyTypeNow(); g_kept.random = drec::RandomOn();
}

// The loadout for a turtle: the user's own with that turtle's weapon, the worn one if he can choose; without one, the one the select screen
// gives him in the tournament mode, where a loadout number is a turtle. The game keeps one loadout for the caller: the last one asked for.
typedef int (*TurtleFn)(uintptr_t gear);           // {items, count} -> 1..4 as pick::TurtleOf
static TurtleFn g_turtleOf = nullptr;
static uint64_t TurtleLoadout(uint64_t user, uintptr_t pad, int turtle, int worn, int& index) {
    const char* const tmnt = "CHAR_TMNT_MSTR";
    int of[16] = {}, n = g_turtleOf ? (int)script::Call(kLoadoutCount, {user, pad, P(tmnt)}) : 0;
    if (n > 16) n = 16;
    for (int i = 0; i < n; ++i) if (const uint64_t l = script::Call(kGetLoadout, {user, pad, P(tmnt), (uint64_t)i})) of[i] = g_turtleOf((uintptr_t)l + 0x20);
    index = pick::LoadoutOf(turtle, worn, of, n);
    std::string s;
    for (int i = 0; i < n; ++i) s += (i ? " " : "") + std::to_string(of[i]);
    Log("ql: turtle %d; in the loadouts: %s -> %d", turtle, s.c_str(), index);
    if (index >= 0) return script::Call(kGetLoadout, {user, pad, P(tmnt), (uint64_t)index});
    index = turtle - 1;
    return script::Call(kGetLoadout, {2, pad, P(tmnt), (uint64_t)index});
}

// what PlayerSelect.mko does when both players and the stage are chosen
static void SetupMatch() {
    Request r;
    { std::lock_guard<std::mutex> l(g_mtx); r = g_req; }
    const uintptr_t gi = ij2::GameInfo();
    const uintptr_t info[2] = {ij2::GetInfo(0), ij2::GetInfo(1)};
    if (!gi || !info[0] || !info[1]) { Log("ql: no players"); return; }
    // the user's controller: his profile has the levels and loadouts. Numbers from 8 on are the game's own.
    uintptr_t pad = 0;
    int dummy = 1;
    for (int i = 0; i < 2 && !pad; ++i) { const uintptr_t c = mem::ReadOr<uintptr_t>(info[i] + 0x30, 0); if (c && mem::ReadOr<int>(c, 99) < 8) { pad = c; dummy = 1 - i; } }
    const std::string was[2] = {CharName(0), CharName(1)}, stageWas = StageName();
    const std::string stage = r.stage.empty() ? stageWas : r.stage;
    const std::string want[2] = {r.p1, r.p2};
    std::string name[2], skin[2];                  // name: the character to the game; the turtles are one
    int turtle[2];
    uint64_t level[2];
    bool changed[2];
    for (int i = 0; i < 2; ++i) {
        changed[i] = !want[i].empty() && _stricmp(want[i].c_str(), was[i].c_str()) != 0;
        turtle[i] = pick::TurtleOf(changed[i] ? want[i] : was[i]);
        name[i] = pick::GameChar(changed[i] ? want[i] : was[i]);
        skin[i] = changed[i] ? "" : Str((uintptr_t)script::Call(kSkinOf, {info[i]}));
        level[i] = changed[i] ? script::Call(kLevel, {pad, P(name[i].c_str())}) : script::Call(kLevelOf, {info[i]});
    }
    Log("ql: %s, %s (level %d%s) against %s (level %d%s), controller %d", stage.c_str(), name[0].c_str(), (int)level[0], changed[0] ? ", new" : "", name[1].c_str(), (int)level[1],
        changed[1] ? ", new" : "", pad ? mem::ReadOr<int>(pad, -1) : -1);
    script::Call(kSetMatch, {gi, P(stage.c_str()), P(name[0].c_str()), P(name[1].c_str()), P(skin[0].c_str()), P(skin[1].c_str()), level[0], level[1], 0, 0, 0, 0});
    const bool newStage = _stricmp(stage.c_str(), stageWas.c_str()) != 0;
    const std::string area = newStage ? "" : AreaName();
    script::Call(kSetArea, {gi, area.empty() ? 0 : P(area.c_str())});
    int loadoutOf[2] = {-1, -1};
    for (int i = 0; i < 2; ++i) if (changed[i] || turtle[i]) {   // setting the match makes a turtle a mere TMNT again
        const uint64_t user = script::Call(kLoadoutUser, {});
        int index = changed[i] || !g_kept.valid ? (int)script::Call(kDefaultLoadout, {user, pad, P(name[i].c_str())}) : g_kept.practice[oLoadout + i];
        const uint64_t loadout = turtle[i] ? TurtleLoadout(user, pad, turtle[i], index, index) : script::Call(kGetLoadout, {user, pad, P(name[i].c_str()), (uint64_t)index});
        script::Call(kSetLoadout, {info[i], loadout, (uint64_t)index});
        loadoutOf[i] = index;
        Log("ql: P%d is %s, loadout %d", i + 1, CharName(i).c_str(), index);
    }
    script::Call(kPalettes, {});
    g_kept.sameDummy = !changed[dummy];
    if (const uintptr_t gpi = g_kept.valid ? revn::PracticeInfo() : 0) {
        uint8_t o[kPracticeLen], d[kPracticeLen];
        memcpy(o, g_kept.practice, kPracticeLen); memcpy(d, g_kept.defaults, kPracticeLen);
        for (int i = 0; i < 2; ++i) { if (loadoutOf[i] >= 0) o[oLoadout + i] = (uint8_t)loadoutOf[i]; if (changed[i]) o[oPower + i] = 0; }
        if (newStage) o[oArea] = 0;
        for (int k : {(int)oArea, (int)oC, (int)oLoadout, oLoadout + 1}) d[k] = o[k];   // already so: a difference here means yet another start
        mem::WriteRaw(gpi + kPractice, o, kPracticeLen);
        mem::WriteRaw(gpi + kDefaults, d, kPracticeLen);
        mem::Write<int>(gpi + kKeep, 1);
        mem::Write<int>(gpi + 0x150, script::Call(kUserOf, {info[1]}) == 0);   // as PracticeModeInit: P2 is the AI
    }
}
// the practice mode has just cleared the AI options of one fighter
static void h_AiDefaults() {
    const uintptr_t at = (uintptr_t)script::Arg(0), gpi = revn::PracticeInfo();
    o_AiDefaults();
    if (g_phase != Phase::Loading || !g_kept.valid || !gpi) return;
    for (int i = 0; i < 2; ++i) if (at == gpi + kAi + i * kAiStride) {
        uint8_t v[kAiLen];
        memcpy(v, g_kept.ai[i], kAiLen);
        v[kReversal - kAiFrom] = v[kWakeUp - kAiFrom] = 0;   // RANDOM: a number in the list of the dummy's moves
        mem::WriteRaw(at + kAiFrom, v, kAiLen);
    }
}
static void h_Started() {
    o_Started();                                   // copies PRACTICE OPTIONS to the defaults
    if (g_phase != Phase::Loading) return;
    const uintptr_t gpi = revn::PracticeInfo();
    if (g_kept.valid && gpi) {
        uint8_t d[kPracticeLen];
        if (mem::ReadRaw(gpi + kDefaults, d, kPracticeLen)) {
            for (int k = 0; k < kPracticeLen; ++k) if (k != oArea && k != oC && k != oLoadout && k != oLoadout + 1) d[k] = g_kept.defaults[k];
            mem::WriteRaw(gpi + kDefaults, d, kPracticeLen);
        }
        script::Call(kWakeUpList, {gpi}); script::Call(kReversalList, {gpi});   // REVERSAL and WAKEUP MODE may be on already
    }
    g_phase = Phase::Idle;
    g_choices = g_kept.valid && g_kept.sameDummy ? 600 : 0;
    if (g_kept.valid) drec::KeepAfterLoad(g_kept.enemy, g_kept.random);
    Log("ql: the new fight runs after %.1f s: %s (%s), %s, %s", (GetTickCount64() - g_since) / 1000.0, StageName().c_str(), AreaName().c_str(), CharName(0).c_str(), CharName(1).c_str());
}
// MOVE HIGHLIGHTS belongs to MOVE LIST, the first row of the pause menu, not to the first row of our submenu
static void h_ShowMoves() { if (g_down || !psel::InSubmenu()) o_ShowMoves(); }
static void h_HideMoves() { if (g_down || !psel::InSubmenu()) o_HideMoves(); }   // would play its fade-out
static void h_MouseBack() {
    o_MouseBack();
    if (!g_down && psel::InSubmenu() && script::Result() && psel::GoBack()) script::SetResult(0);
}

static void h_RunItem() {
    if (g_phase == Phase::Asked && !g_down) {
        g_phase = Phase::Leaving;
        psel::Closed();
        KeepOptions();
        Log("ql: leaving the pause menu (row %08X)", (unsigned)script::Arg(0));
        if (script::Run(Hash("JumpToReplayMenu"), {})) return;   // unloads the pause menu, then starts another mode: no question first
        g_phase = Phase::Idle;
    }
    if (!g_down && rp::Row((uint32_t)script::Arg(0))) return;
    if (g_allowed && !g_down && psel::Row((uint32_t)script::Arg(0))) return;
    if (g_allowed && !g_down && (uint32_t)script::Arg(0) == pm::kRowFunction) pm::RowStarted();
    o_RunItem();
}
static void h_Launch() {
    if (g_phase == Phase::Leaving && !g_down) {
        static const char* const file = _strdup("Practice.mko");   // stays when the mod is reloaded
        g_phase = Phase::Loading;
        Log("ql: launch %s %08X replaced", Str((uintptr_t)script::Arg(0)).c_str(), (unsigned)script::Arg(1));
        SetupMatch();
        script::SetArg(0, P(file));
        script::SetArg(1, Hash("PracticeModeWithFade"));
    }
    o_Launch();
}

void Tick(bool offlinePractice, bool paused) {
    g_allowed = offlinePractice;
    g_paused = paused;
    if (!paused && psel::InSubmenu()) psel::Closed();
    const Phase p = g_phase;
    if (p == Phase::Idle) return;
    const ULONGLONG t = GetTickCount64() - g_since;
    if ((p == Phase::Asked || p == Phase::Leaving) && t > 3000) { Log("ql: the pause menu did not answer"); g_accept = false; g_phase = Phase::Idle; }
    if (p == Phase::Loading && t > 90000) { Log("ql: the new fight did not come"); g_phase = Phase::Idle; }
}
void GameThread() {
    if (g_choices <= 0) return;
    --g_choices;
    const uintptr_t gpi = revn::PracticeInfo();
    if (!gpi) return;
    bool done = true;
    for (int i = 0; i < 2; ++i) for (int k : {kReversal, kWakeUp}) {   // the moves the mod adds to the list come a little later
        const uint8_t want = g_kept.ai[i][k - kAiFrom];
        const uintptr_t ai = gpi + kAi + i * kAiStride;
        if (!want || mem::ReadOr<uint8_t>(ai + k, 0) == want) continue;
        if (mem::ReadOr<int>(ai + (k == kReversal ? 0x28 : 0x18) + 8, 0) > want - 1) mem::Write<uint8_t>(ai + k, want); else done = false;
    }
    if (done) { g_choices = 0; Log("ql: reversal and wake-up attack as before"); }
}

bool InstallHooks() {
    if (!script::Init()) return false;
    for (uint32_t h : {kRunItem, kLaunch, kSetMatch, kSetArea, kLoadoutUser, kDefaultLoadout, kGetLoadout, kSetLoadout, kLoadoutCount, kLevel, kSkinOf, kLevelOf, kPalettes, kUserOf, kAiDefaults, kMouseBack, kShowMoves, kHideMoves, kStarted, kAreaNow, kWakeUpList, kReversalList})
        if (!script::Native(h)) { Log("ql: native %08X not found - PLAYER SELECT stays as it is", h); return false; }
    {   // sub rsp / ... / jmp area; area: ... at +E: mov rcx, [world]
        const uintptr_t w = script::Native(kAreaNow);
        int32_t r = 0;
        uint8_t j = 0, c[3] = {};
        if (mem::ReadRaw(w + 0x20, &j, 1) && j == 0xE9 && mem::ReadRaw(w + 0x21, &r, 4)) {
            const uintptr_t f = w + 0x25 + r + 0xE;
            if (mem::ReadRaw(f, c, 3) && c[0] == 0x48 && c[1] == 0x8B && c[2] == 0x0D && mem::ReadRaw(f + 3, &r, 4)) g_world = f + 7 + r;
        }
        if (!g_world) Log("ql: the area of the stage is not known - a new load starts in the first one");
    }
    {   // (info, loadout, number): args / jmp f; f +9D: call turtle of the gear
        const uintptr_t w = script::Native(kSetLoadout);
        int32_t r = 0;
        uint8_t j = 0;
        if (mem::ReadRaw(w + 0x19, &j, 1) && j == 0xE9 && mem::ReadRaw(w + 0x1A, &r, 4)) {
            const uintptr_t f = w + 0x1E + r;
            if (mem::ReadRaw(f + 0x9D, &j, 1) && j == 0xE8 && mem::ReadRaw(f + 0x9E, &r, 4)) g_turtleOf = (TurtleFn)(f + 0xA2 + r);
        }
        if (!g_turtleOf) Log("ql: the weapon of a turtle cannot be read - turtles wear the loadouts of the tournament mode");
    }
    const struct { uint32_t h; void* to; void** orig; } hooks[] = {{kRunItem, (void*)h_RunItem, (void**)&o_RunItem}, {kLaunch, (void*)h_Launch, (void**)&o_Launch}, {kAiDefaults, (void*)h_AiDefaults, (void**)&o_AiDefaults},
        {kMouseBack, (void*)h_MouseBack, (void**)&o_MouseBack}, {kShowMoves, (void*)h_ShowMoves, (void**)&o_ShowMoves}, {kHideMoves, (void*)h_HideMoves, (void**)&o_HideMoves}, {kStarted, (void*)h_Started, (void**)&o_Started}};
    for (auto& x : hooks) if (MH_CreateHook((void*)script::Native(x.h), x.to, x.orig) != MH_OK) { Log("ql: hook on %08X failed", x.h); return false; }
    for (auto& x : hooks) MH_EnableHook((void*)script::Native(x.h));
    g_ready = true;
    pm::UseSignal();
    Log("ql: ready");
    return true;
}
void Shutdown() { g_down = true; g_accept = false; }

}
