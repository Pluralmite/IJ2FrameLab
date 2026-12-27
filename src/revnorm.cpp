#include "revnorm.h"
#include "memory.h"
#include "log.h"
#include "movelist.h"
#include <map>
#include <cstdio>
#include <windows.h>
#include "MinHook.h"
#include <cstring>
#include <vector>
#include <atomic>
#include <mutex>

namespace revn {

// ---- layout (Injustice2.exe, Dec 2026 Steam build; every step is validated at run time) -----------------------
// GPracticeInfo (returned by the script native with hash 0x638F5DA8), per AI fighter a block at +0x48 / +0x88:
//   block +0x0C  byte  REVERSAL MODE         +0x0D  byte  REVERSAL ATTACK selection (1-based index into its list)
//   block +0x0E  byte  WAKEUP MODE           +0x0F  byte  WAKEUP ATTACK selection (0 = RANDOM)
//   block +0x28  TArray<Command*> reversal list  { Command** data; int count; int capacity; }
//   block +0x18  TArray<Command*> wake-up list
// Command (in the character script's data, 0x1D8 bytes): the game's AI performs one by playing its inputs
//   +0x00  const char* name        "SU_AntiAirGrab", "MoveListThrow", "BackDash" ...
//   +0x0C  uint32 button           0x8000000F light (1), ..10 medium (2), ..11 heavy (3), ..12 power, ..19 meter burn, ..1A throw
//   +0x10 / +0x18  uint32* inputs  directions before the button, ended by 0xFFFFFFFF:
//                                  0x80000001 towards, ..02 away, ..03 up, ..04 down, ..21 down-away, ..22 down-towards
// Basic attacks have no command of their own (a plain button press needs none), so we make them: a copy of one of the
// list's simple commands with the name, the button and the inputs replaced.
static const uintptr_t kBlock[2] = {0x48, 0x88};
enum { kReversal = 0, kWakeup = 1, kKinds = 2 };
static const uintptr_t kListOff[kKinds] = {0x28, 0x18}, kSelOff[kKinds] = {0x0D, 0x0F};
static const char* const kKindName[kKinds] = {"reversal", "wake-up"};
static const size_t kCmdSize = 0x1D8;
static const int kMaxSynth = 20;
static const int kSlots = 2 * kKinds;   // slot = fighter block * kKinds + kind
static const uint32_t kButtonMB = 0x80000019u;

struct Arr { uint64_t data; int32_t count; int32_t cap; };

struct Added {
    uint64_t data = 0;            // the list's buffer when we appended
    int orig = 0;                 // its length before
    std::vector<uint64_t> cmds;   // what we appended, in order
};

static uintptr_t g_gpi = 0;
static bool g_resolved = false;
static Added g_added[kSlots];
static char g_status[160] = "off";
bool g_enabled = true;
static std::string g_lastLogged[kSlots];
static bool g_known[kSlots] = {};   // the appended set came from the move list (not the fallback twelve)
static int g_mlGen[kSlots] = {};

static bool ReadStr(uintptr_t p, std::string& out) {
    char b[64];
    if (!mem::LooksLikePointer(p) || !mem::ReadRaw(p, b, sizeof(b))) return false;
    size_t n = 0;
    while (n < sizeof(b) && b[n]) { if (b[n] < 0x20 || b[n] > 0x7e) return false; ++n; }
    if (n == 0 || n == sizeof(b)) return false;
    out.assign(b, n);
    return true;
}
static bool CmdName(uint64_t cmd, std::string& out) {
    uint64_t np = 0;
    return mem::LooksLikePointer(cmd) && mem::Read((uintptr_t)cmd, np) && ReadStr((uintptr_t)np, out);
}

// The script-native table holds { uint32 hash; uint32 1; void* fn } entries.
static uintptr_t FindNative(uint32_t hash) {
    const uintptr_t base = mem::ModuleBase();
    const size_t size = mem::ModuleSize();
    uint8_t key[8] = {0, 0, 0, 0, 0x01, 0x00, 0x00, 0x00};
    memcpy(key, &hash, 4);
    std::vector<uint8_t> buf(1 << 20);
    for (size_t off = 0; off < size; off += buf.size()) {
        size_t n = size - off < buf.size() ? size - off : buf.size();
        if (!mem::ReadRaw(base + off, buf.data(), n)) continue;   // a section that cannot be read
        for (size_t i = 0; i + 16 <= n; i += 8) {
            if (memcmp(&buf[i], key, 8) != 0) continue;
            uint64_t fn = 0;
            memcpy(&fn, &buf[i + 8], 8);
            if (fn >= base && fn < base + size) return (uintptr_t)fn;
        }
    }
    return 0;
}
static uintptr_t RelTarget(uintptr_t at, uint8_t opcode) {   // E8 / E9 rel32 at `at`
    uint8_t c[5];
    if (!mem::ReadRaw(at, c, 5) || c[0] != opcode) return 0;
    int32_t rel = 0;
    memcpy(&rel, &c[1], 4);
    return at + 5 + rel;
}

// native 0x638F5DA8:  sub rsp,28 / call X / ...   with   X: lea rax,[GPracticeInfo] / ret
static uintptr_t FindPracticeInfo() {
    const uintptr_t base = mem::ModuleBase();
    const size_t size = mem::ModuleSize();
    uintptr_t fn = FindNative(0x638F5DA8);
    uint8_t c[4];
    if (!fn || !mem::ReadRaw(fn, c, 4) || c[0] != 0x48 || c[1] != 0x83 || c[2] != 0xEC || c[3] != 0x28) return 0;
    uintptr_t getter = RelTarget(fn + 4, 0xE8);
    uint8_t g[8];
    if (!getter || !mem::ReadRaw(getter, g, sizeof(g)) || g[0] != 0x48 || g[1] != 0x8D || g[2] != 0x05 || g[7] != 0xC3) return 0;
    int32_t rel = 0;
    memcpy(&rel, &g[3], 4);
    uintptr_t obj = getter + 7 + rel;
    return obj > base && obj < base + size ? obj : 0;
}

// ---- performing a basic attack on the right frame ----------------------------------------------------------------
// The game asks the dummy for its reversal / wake-up attack before the fighter can press a button and plays the
// command's inputs at once. A special move is accepted early; a plain button press is not, so played at once nothing
// comes out. For our commands the "perform command" native is therefore intercepted: the request is kept and the
// inputs are played on the first frame a button press can start an attack.
//   native 0x7ECC275A -> jmp PerformCommand(mover, command, flag)
typedef void (*PerformFn)(uintptr_t mover, uintptr_t cmd, int flag);
static PerformFn o_Perform = nullptr;

struct Synth { uint8_t blob[kCmdSize]; uint32_t seq[4]; char name[48]; bool mb; };
static Synth g_syn[kSlots][kMaxSynth];
static Synth g_mbPress[kSlots];        // "press meter burn": played after F3 / B3 has started
static std::atomic<int> g_live[kSlots];   // how many of g_syn[slot] are in the game's list right now

struct Pending {
    int stage = 0;                     // 0 none, 1 waiting to play the attack, 2 attack played, waiting to press meter burn
    uintptr_t mover = 0, cmd = 0, mbCmd = 0;
    int flag = 1, who = 1, kind = 0;
    uint64_t frame = 0, played = 0;
    char name[48] = "";
};
static Pending g_pend;                 // game thread only
static uint64_t g_simFrame = 0;
static uint32_t g_flags[2] = {0, 0};
static const int kGiveUp[kKinds] = {12, 40};   // frames: hit again or knocked down instead of being able to act
// Meter-burn F3 / B3: the game takes the meter-burn press only early in the attack. Measured on Superman's F3 (frames
// after our play): 0, 1, 2 too early, 3 and 4 armoured, 5 and later not. Pressed on both frames that worked.
static const int kMbFirst = 3, kMbLast = 4;
static int g_dbgLog = 0;   // test switch (bot command "revdbg 1"): log the fighter's flags every frame of a request

static const Synth* FindOurs(uintptr_t cmd, int& slot) {   // (game thread: plain memory only)
    for (int sl = 0; sl < kSlots; ++sl)
        for (int i = 0; i < kMaxSynth && i < g_live[sl].load(); ++i)
            if ((uintptr_t)g_syn[sl][i].blob == cmd) { slot = sl; return &g_syn[sl][i]; }
    return nullptr;
}

static void h_Perform(uintptr_t mover, uintptr_t cmd, int flag) {
    int slot = 0;
    const Synth* sy = cmd ? FindOurs(cmd, slot) : nullptr;
    if (sy) {
        g_pend = Pending();
        g_pend.stage = 1; g_pend.mover = mover; g_pend.cmd = cmd; g_pend.flag = flag; g_pend.frame = g_simFrame;
        g_pend.kind = slot % kKinds;
        g_pend.mbCmd = sy->mb ? (uintptr_t)g_mbPress[slot].blob : 0;
        snprintf(g_pend.name, sizeof(g_pend.name), "%s", sy->name + 4);
        g_pend.who = (g_flags[0] & 0x4000) && !(g_flags[1] & 0x4000) ? 0 : 1;   // the fighter in a reaction
        if (g_dbgLog) Log("revnorm: %s request %s at f%llu (P%d flags %X)", kKindName[g_pend.kind], g_pend.name, (unsigned long long)g_simFrame, g_pend.who + 1, g_flags[g_pend.who]);
        return;
    }
    o_Perform(mover, cmd, flag);
}

// Game thread, after each simulated frame. A button press can start an attack once the fighter's "in a reaction" flag
// (0x4000) is gone: after block stun that is the first free frame, after a knockdown the frame the get-up turns from
// 0x6202 (only special moves are taken: presses on those frames were dropped in every test) to 0x2003. Played then,
// the attack begins on the next frame - the same as a perfectly timed press by hand.
void OnSimFrame(unsigned long long frame, unsigned p1Flags, unsigned p2Flags) {
    g_simFrame = frame;
    g_flags[0] = p1Flags; g_flags[1] = p2Flags;
    if (!g_pend.stage) return;
    // A request is only good for the fight it was made in: once our entries are out of the lists (practice left, option
    // off, unload) or the frame counter has restarted (a new fight), it is dropped, never replayed.
    int live = 0;
    for (int sl = 0; sl < kSlots; ++sl) live += g_live[sl].load();
    if (!live || frame < g_pend.frame || frame < g_pend.played) { g_pend.stage = 0; return; }
    const uint32_t f = g_flags[g_pend.who];
    if (g_pend.stage == 1) {
        const int age = (int)(frame - g_pend.frame);
        if (g_dbgLog && age <= 80) Log("revnorm:   +%d flags %X", age, f);
        if (!(f & 0x4000)) {
            o_Perform(g_pend.mover, g_pend.cmd, g_pend.flag);   // the game's own path, now that a press can register
            if (g_logVerbose || g_dbgLog) Log("revnorm: P%d %s %s played %d frame(s) after the request (flags %X)", g_pend.who + 1, kKindName[g_pend.kind], g_pend.name, age, f);
            g_pend.played = frame;
            g_pend.stage = g_pend.mbCmd ? 2 : 0;
        } else if (age > kGiveUp[g_pend.kind]) {
            g_pend.stage = 0;
            Log("revnorm: P%d %s %s dropped (not free after %d frames, flags %X)", g_pend.who + 1, kKindName[g_pend.kind], g_pend.name, age, f);
        }
    } else if (g_pend.stage == 2) {
        const int since = (int)(frame - g_pend.played);
        if (g_dbgLog) Log("revnorm:   mb +%d flags %X", since, f);
        if (since >= kMbFirst && (f & 0x1000)) { o_Perform(g_pend.mover, g_pend.mbCmd, 1); if (g_dbgLog) Log("revnorm:   meter burn pressed"); }   // only while the attack is running
        if (since >= kMbLast) g_pend.stage = 0;
    }
}

bool InstallHooks() {
    uintptr_t thunk = FindNative(0x7ECC275A);
    uintptr_t perform = thunk ? RelTarget(thunk + 0x28, 0xE9) : 0;
    static const uint8_t prolog[] = {0x48, 0x85, 0xD2, 0x74, 0x76, 0x48, 0x89, 0x5C, 0x24, 0x08};   // test rdx,rdx / je / mov [rsp+8],rbx
    uint8_t got[sizeof(prolog)];
    if (!perform || !mem::ReadRaw(perform, got, sizeof(got)) || memcmp(got, prolog, sizeof(prolog)) != 0) {
        Log("revnorm: perform-command code not recognised (thunk %llX, target %llX) - reversal normals are off", (unsigned long long)thunk, (unsigned long long)perform);
        return false;
    }
    if (MH_CreateHook((void*)perform, (void*)&h_Perform, (void**)&o_Perform) != MH_OK || MH_EnableHook((void*)perform) != MH_OK) {
        o_Perform = nullptr;
        Log("revnorm: hook failed - reversal normals are off");
        return false;
    }
    Log("revnorm: hook perform-command at rva %llX", (unsigned long long)(perform - mem::ModuleBase()));
    return true;
}

// ---- row labels ---------------------------------------------------------------------------------------------------
// The AI OPTIONS rows show [Movelist, <command name>]. Our commands are named "FLR:<the attack's real name>" (with
// "+MB" after it for the meter-burn versions), so the lookup can be told apart from the move list's own and answered
// with "B1 - <the game's name for the attack>".
static const char kTag[] = "FLR:";
bool IsRowKey(const char* section, const char* key) {
    return section && key && strcmp(section, "Movelist") == 0 && strncmp(key, kTag, 4) == 0;
}
std::string BaseKey(const char* key) {
    std::string k(key + 4);
    const size_t plus = k.find('+');
    return plus == std::string::npos ? k : k.substr(0, plus);
}
const wchar_t* Label(const char* key, const wchar_t* gameText) {
    static std::map<std::string, std::wstring> labels;   // game thread only; entries are never removed, so pointers stay good
    const std::string base = BaseKey(key);
    const size_t us = base.find('_');
    std::string note = movelist::Notation(us == std::string::npos ? base : base.substr(us + 1));
    if (strchr(key + 4, '+')) note += " MB";
    std::wstring w(note.begin(), note.end());
    if (gameText && *gameText && wcsncmp(gameText, L"BUG_ME", 6) != 0) { w += L" - "; w += gameText; }
    std::wstring& slot = labels[key];
    slot = w;
    return slot.c_str();
}

static uintptr_t ListAt(int slot) { return g_gpi + kBlock[slot / kKinds] + kListOff[slot % kKinds]; }
static uintptr_t SelAt(int slot) { return g_gpi + kBlock[slot / kKinds] + kSelOff[slot % kKinds]; }

static bool ReadArr(int slot, Arr& a) {
    return mem::Read(ListAt(slot), a) && mem::LooksLikePointer(a.data) && a.count > 0 && a.count <= a.cap && a.cap <= 512;
}

// our entries are still the tail of this list
static bool StillOurs(int slot, const Arr& a) {
    const Added& ad = g_added[slot];
    if (ad.cmds.empty() || a.data != ad.data || a.count != ad.orig + (int)ad.cmds.size()) return false;
    for (size_t i = 0; i < ad.cmds.size(); ++i)
        if (mem::ReadOr<uint64_t>((uintptr_t)a.data + (ad.orig + i) * 8, 0) != ad.cmds[i]) return false;
    return true;
}

static void ClampSelection(int slot, int count) {
    uint8_t sel = 0;
    if (mem::Read(SelAt(slot), sel) && (int)sel > count) {
        uint8_t one = 1;
        mem::Write(SelAt(slot), one);
        Log("revnorm: %s list %d: selection %d is past the end (%d), set to 1", kKindName[slot % kKinds], slot / kKinds, (int)sel, count);
    }
}

struct Cand { int btn; const char* dir; uint32_t code; bool mb; };
static const Cand kCand[] = {
    {1, "", 0, false}, {1, "AWAY", 2, false}, {1, "TOWARDS", 1, false}, {1, "DOWN", 4, false}, {1, "DOWNAWAY", 0x21, false}, {1, "DOWNTOWARDS", 0x22, false},
    {2, "", 0, false}, {2, "AWAY", 2, false}, {2, "TOWARDS", 1, false}, {2, "DOWN", 4, false}, {2, "DOWNAWAY", 0x21, false}, {2, "DOWNTOWARDS", 0x22, false},
    {3, "", 0, false}, {3, "AWAY", 2, false}, {3, "TOWARDS", 1, false}, {3, "DOWN", 4, false}, {3, "DOWNAWAY", 0x21, false}, {3, "DOWNTOWARDS", 0x22, false},
    {3, "AWAY", 2, true}, {3, "TOWARDS", 1, true},   // meter-burn B3 / F3: the attack, then meter burn while it starts
};

static void MakeCommand(Synth& sy, const uint8_t* tmpl, const std::string& name, uint32_t dirCode, uint32_t button, bool mb) {
    memcpy(sy.blob, tmpl, kCmdSize);
    snprintf(sy.name, sizeof(sy.name), "%s", name.c_str());
    sy.mb = mb;
    int si = 0;
    if (dirCode) sy.seq[si++] = 0x80000000u | dirCode;
    for (; si < 4; ++si) sy.seq[si] = 0xFFFFFFFFu;
    const uint64_t namePtr = (uint64_t)(uintptr_t)sy.name, seqPtr = (uint64_t)(uintptr_t)sy.seq;
    memcpy(sy.blob + 0x00, &namePtr, 8);
    memcpy(sy.blob + 0x0C, &button, 4);
    memcpy(sy.blob + 0x10, &seqPtr, 8);
    memcpy(sy.blob + 0x18, &seqPtr, 8);
}

static void Append(int slot, const Arr& a) {
    std::vector<uint64_t> cur(a.count);
    if (!mem::ReadRaw((uintptr_t)a.data, cur.data(), a.count * 8)) return;
    // the character's prefix ("SU_") from the specials, and a plain command to copy
    std::string prefix, first, n;
    uint64_t tmpl = 0;
    int tmplRank = 0;
    for (uint64_t c : cur) {
        if (!CmdName(c, n)) return;   // not a list of commands as we know them
        if (first.empty()) first = n;
        const size_t us = n.find('_');
        if (prefix.empty() && us != std::string::npos && us >= 2 && us <= 4) prefix = n.substr(0, us + 1);
        const int rank = n == "MoveListThrow" ? 3 : n == "BackDash" ? 2 : 1;
        if (rank > tmplRank) { tmplRank = rank; tmpl = c; }
    }
    uint8_t tb[kCmdSize];
    if (prefix.empty() || !tmpl || !mem::ReadRaw((uintptr_t)tmpl, tb, kCmdSize)) return;
    // which basic attacks this character has: from the game's move list when it has been read, else the usual twelve
    const std::map<std::string, movelist::Entry> ml = movelist::Table();
    bool known = false;
    for (auto& e : ml) known |= e.first.compare(0, prefix.size() + 6, prefix + "ATTACK") == 0;
    Added ad;
    ad.data = a.data;
    ad.orig = a.count;
    std::string names;
    int k = 0;
    for (const Cand& cd : kCand) {
        const std::string nm = prefix + "ATTACK" + char('0' + cd.btn) + cd.dir;
        if (known ? ml.find(nm) == ml.end() : cd.code > 4) continue;
        if (k >= kMaxSynth || a.count + k >= a.cap) break;
        Synth& sy = g_syn[slot][k];
        MakeCommand(sy, tb, std::string(kTag) + nm + (cd.mb ? "+MB" : ""), cd.code, 0x80000000u | (uint32_t)(0x0E + cd.btn), cd.mb);
        ad.cmds.push_back((uint64_t)(uintptr_t)sy.blob);
        names += (names.empty() ? "" : " ") + movelist::Notation(nm.substr(prefix.size())) + (cd.mb ? "MB" : "");
        ++k;
    }
    MakeCommand(g_mbPress[slot], tb, std::string(kTag) + "MB", 0, kButtonMB, false);
    const std::string sig = first + "|" + names + (known ? "" : "?");
    if (g_lastLogged[slot] != sig) {
        g_lastLogged[slot] = sig;
        Log("revnorm: %s list %d: %d entries (%s...), prefix %s, move list %s, adding %d: %s", kKindName[slot % kKinds], slot / kKinds, a.count, first.c_str(),
            prefix.c_str(), known ? "read" : "not read yet (usual twelve)", (int)ad.cmds.size(), names.c_str());
    }
    if (ad.cmds.empty()) return;
    // entries first, then the length, so the game never sees a length that covers unwritten slots
    if (!mem::WriteRaw((uintptr_t)a.data + a.count * 8, ad.cmds.data(), ad.cmds.size() * 8)) return;
    int32_t newCount = a.count + (int)ad.cmds.size();
    if (!mem::Write(ListAt(slot) + 8, newCount)) return;
    g_added[slot] = ad;
    g_live[slot] = (int)ad.cmds.size();
    g_known[slot] = known;
    g_mlGen[slot] = movelist::Generation();
}

static void Remove(int slot) {
    Added& ad = g_added[slot];
    if (ad.cmds.empty()) return;
    Arr a;
    if (ReadArr(slot, a) && StillOurs(slot, a)) {
        int32_t c = ad.orig;
        mem::Write(ListAt(slot) + 8, c);
        ClampSelection(slot, ad.orig);
        Log("revnorm: %s list %d: %d attacks taken out again", kKindName[slot % kKinds], slot / kKinds, (int)ad.cmds.size());
    }
    ad = Added();
    g_live[slot] = 0;
    g_lastLogged[slot].clear();
}

// Tick (render thread) and Shutdown (unload thread) exclude each other, and Tick does nothing once Shutdown has run:
// a Tick still in flight when the mod unloads must not put our entries back into the game's lists.
static std::mutex g_tickMtx;
static bool g_down = false;   // guarded by g_tickMtx

uintptr_t PracticeInfo() {
    static std::once_flag once;
    std::call_once(once, [] {
        g_gpi = FindPracticeInfo();
        g_resolved = true;
        if (g_gpi) Log("revnorm: practice settings at rva %llX", (unsigned long long)(g_gpi - mem::ModuleBase()));
        else Log("revnorm: practice settings not found");
    });
    return g_gpi;
}

void Tick(bool offlinePractice) {
    std::lock_guard<std::mutex> tl(g_tickMtx);
    if (g_down) return;
    offlinePractice = offlinePractice && g_enabled && o_Perform;   // without the hook a basic attack would never come out
    if (!g_resolved && !offlinePractice) return;
    if (!PracticeInfo()) { snprintf(g_status, sizeof(g_status), "not available (game build not recognised)"); return; }
    if (!offlinePractice) {
        for (int sl = 0; sl < kSlots; ++sl) Remove(sl);
        snprintf(g_status, sizeof(g_status), !o_Perform ? "not available (game build not recognised)" : g_enabled ? "off (not in practice)" : "off");
        return;
    }
    int total = 0;
    for (int sl = 0; sl < kSlots; ++sl) {
        Arr a;
        if (!ReadArr(sl, a)) { g_added[sl] = Added(); g_live[sl] = 0; continue; }
        // built from the fallback set before the move list was read: do it again now that it is known
        if (StillOurs(sl, a) && !g_known[sl] && movelist::Generation() != g_mlGen[sl] && !movelist::Scanning()) { Remove(sl); if (!ReadArr(sl, a)) continue; }
        if (!StillOurs(sl, a)) {          // a new list (new fight / new character), or the first time
            g_added[sl] = Added();
            g_live[sl] = 0;
            Append(sl, a);
            if (ReadArr(sl, a)) ClampSelection(sl, a.count);
        }
        total += (int)g_added[sl].cmds.size();
    }
    snprintf(g_status, sizeof(g_status), total ? "%d attacks added to REVERSAL / WAKEUP ATTACK" : "nothing to add", total);
}

void Shutdown() {
    std::lock_guard<std::mutex> tl(g_tickMtx);
    g_down = true;
    g_pend.stage = 0;
    if (!g_gpi) return;
    for (int sl = 0; sl < kSlots; ++sl) Remove(sl);
}

const char* Status() { return g_status; }

void DebugSet(unsigned offset, unsigned value) {
    if (!g_gpi || offset >= 0x148) return;
    // the lists (pointer, count, capacity) are not settings: a changed pointer byte crashes the game later
    const unsigned in = offset >= 0x48 && offset < 0xC8 ? (offset - 0x48) % 0x40 : 0;
    if (offset < 0x20 || in >= 0x18) { Log("revnorm: +%X belongs to a list, not written", offset); return; }
    uint8_t b = (uint8_t)value;
    mem::Write(g_gpi + offset, b);
    Log("revnorm: test write practice settings +%X = %u", offset, value);
}
void DebugLog(int on) { g_dbgLog = on; }

}
