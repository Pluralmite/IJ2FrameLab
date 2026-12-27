#include "buffer.h"
#include "memory.h"
#include "log.h"
#include "MinHook.h"
#include "bot.h"
#include "ij2.h"
#include "latepress.h"
#include "padmerge.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <mutex>
#include <deque>
#include <cstdlib>
#include <cstring>

bool KeysAreForOthers();   // dllmain.cpp: a computer where tests run, and another window is in front

namespace ibuf {

bool g_enabled = false;
int g_window = 6;
bool g_probe = true;

// attack-ish buttons: A B X Y LB RB
static const WORD kMask = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X | XINPUT_GAMEPAD_Y |
                          XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER;

using XGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
static XGetStateFn o_XGetState = nullptr;
static std::string g_status = "not initialised";

// shared state (game thread writes tick info, poll thread reads)
static std::atomic<uint64_t> g_tick{0};
static std::atomic<bool> g_busy{false};
static std::atomic<int> g_slot{-1};

static std::mutex g_mtx;
static late::Buffer g_late;              // which presses to repeat
static WORD g_prevButtons = 0;
// injection
static WORD g_injectMask = 0;
static int g_injectPhase = 0;            // 0 idle, 1 = report released, 2.. = report pressed
static int g_injectPolls = 0;
static uint64_t g_injectArmTick = 0;
// probe results
static std::deque<ProbeRow> g_rows;
struct PendingEval { ProbeRow row; uint64_t freeTick; };
static std::vector<PendingEval> g_eval;

static std::atomic<uint32_t> g_lastPress{0};   // low 16: buttons, high 16: d-pad bits
static std::atomic<uint32_t> g_pressSeq{0};
static uint32_t g_pressRing[32];
void LastPress(uint16_t& buttons, uint16_t& dirs) { uint32_t v = g_lastPress.load(); buttons = v & 0xFFFF; dirs = v >> 16; }
uint32_t PressSeq() { return g_pressSeq.load(); }
bool GetPress(uint32_t n, uint16_t& buttons, uint16_t& dirs) {
    uint32_t cur = g_pressSeq.load();
    if (n == 0 || n > cur || cur - n >= 32) return false;
    uint32_t v = g_pressRing[n % 32];
    buttons = v & 0xFFFF; dirs = v >> 16;
    return true;
}
static void RecordPress(uint32_t v) {
    g_lastPress = v;
    uint32_t n = g_pressSeq.load() + 1;
    g_pressRing[n % 32] = v;
    g_pressSeq = n;
}

static std::atomic<bool> g_capture{false};
static std::atomic<bool> g_drain[4];          // per slot: the game gets a neutral pad until this pad has been let go
static padm::PadSet g_pads;                   // every slot, for the mod's own menus (the game listens to all four as well)
static std::atomic<unsigned> g_testSlot{0};   // test helper: the first pad shows up in this slot and the first slot is empty
static std::atomic<bool> g_testFirstOnly{false};   // test helper: listen to the first slot only, as 1.1 did
void SetTestSlot(unsigned slot) { g_testSlot = slot < 4 ? slot : 0; g_pads.Clear(); }
void SetTestFirstSlotOnly(bool on) { g_testFirstOnly = on; g_pads.Clear(); }
// which real slot the game's slot reads; false = the game is told nothing is plugged in there
static bool PhysSlot(DWORD idx, DWORD& phys) {
    const DWORD t = g_testSlot.load();
    phys = idx;
    if (!t) return true;
    if (idx == 0) return false;
    if (idx == t) phys = 0;
    return true;
}
static void ReportPad(DWORD idx, bool connected, const XINPUT_GAMEPAD* g) {
    if (g_testFirstOnly && idx != 0) return;
    padm::PadState s;
    if (connected && g) { s.buttons = g->wButtons; s.lx = g->sThumbLX; s.ly = g->sThumbLY; s.rs = (uint8_t)((g->sThumbRY > 20000) | (g->sThumbRY < -20000) << 1 | (g->sThumbRX < -20000) << 2 | (g->sThumbRX > 20000) << 3); }
    g_pads.Report(idx, connected && g, s);
}
static std::atomic<bool> g_allowed{false};
static std::atomic<bool> g_virtual{false};
static std::atomic<bool> g_botMenus{false};
void SetBotMenus(bool on) { g_botMenus = on; }
void SetVirtualPad(bool on) { g_virtual = on; }
using XGetCapsFn = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);
static XGetCapsFn o_XGetCaps = nullptr;
static DWORD WINAPI h_XGetCaps(DWORD idx, DWORD flags, XINPUT_CAPABILITIES* c) {
    DWORD phys;
    if (!PhysSlot(idx, phys)) return ERROR_DEVICE_NOT_CONNECTED;
    DWORD r = o_XGetCaps(phys, flags, c);
    if (phys == 0 && c && r != ERROR_SUCCESS && g_virtual) {
        memset(c, 0, sizeof(*c));
        c->Type = XINPUT_DEVTYPE_GAMEPAD; c->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
        c->Gamepad.wButtons = 0xF3FF; c->Gamepad.bLeftTrigger = c->Gamepad.bRightTrigger = 255;
        c->Gamepad.sThumbLX = c->Gamepad.sThumbLY = c->Gamepad.sThumbRX = c->Gamepad.sThumbRY = 32767;
        return ERROR_SUCCESS;
    }
    return r;
}
void SetAllowed(bool on) { g_allowed = on; }
bool Allowed() { return g_allowed; }
void SetCapture(bool on) {
    if (on == g_capture.load()) return;
    g_capture = on;
    if (!on) for (auto& d : g_drain) d = true;
}
void RealPad(uint16_t& buttons, int16_t& lx, int16_t& ly) {
    const padm::PadState s = g_pads.Get();
    buttons = s.buttons; lx = s.lx; ly = s.ly;
}
uint8_t RealRightStick() { return g_pads.Get().rs; }
// While the mod's screen is open the game gets a neutral pad in every slot, and after it closes each pad stays
// neutral until it has been let go (so the press that closed the screen does not reach the game's menu).
static bool Swallow(DWORD idx, XINPUT_STATE* st) {
    if (idx >= 4) return false;
    if (!g_capture) {
        if (!g_drain[idx]) return false;
        const XINPUT_GAMEPAD& g = st->Gamepad;
        if (g.wButtons == 0 && std::abs((int)g.sThumbLX) < 9000 && std::abs((int)g.sThumbLY) < 9000 && g.bLeftTrigger < 40 &&
            g.bRightTrigger < 40)
            g_drain[idx] = false;
    }
    memset(&st->Gamepad, 0, sizeof(st->Gamepad));
    return true;
}
static DWORD Captured(DWORD idx, DWORD phys, XINPUT_STATE* st, DWORD r);
static DWORD WINAPI h_XGetState(DWORD idx, XINPUT_STATE* st) {
    DWORD phys;
    if (!PhysSlot(idx, phys)) { ReportPad(idx, false, nullptr); return ERROR_DEVICE_NOT_CONNECTED; }
    DWORD r = o_XGetState(phys, st);
    if (st && r == ERROR_SUCCESS && KeysAreForOthers()) memset(&st->Gamepad, 0, sizeof(st->Gamepad));
    if (st) {
        if (!bot::Running()) {
            ReportPad(idx, r == ERROR_SUCCESS, &st->Gamepad);
            if (r == ERROR_SUCCESS && Swallow(idx, st)) return r;
        } else if (phys != 0) ReportPad(idx, false, nullptr);   // a script is playing: only its pad counts
    }
    return Captured(idx, phys, st, r);
}
// the extended buffer on what the game is about to read from pad 1
static void Extend(XINPUT_STATE* st) {
    std::lock_guard<std::mutex> l(g_mtx);
    WORD btn = st->Gamepad.wButtons;
    WORD pressed = (WORD)(btn & ~g_prevButtons & kMask);
    g_prevButtons = btn;
    uint64_t tick = g_tick.load();
    if (pressed) g_late.Add(tick, pressed, g_capture || !g_allowed || ij2::GamePaused());
    // extended buffer: rewrite the report around the first free frame
    if (!g_allowed) { g_injectPhase = 0; g_injectMask = 0; }
    if (g_injectPhase == 1) {
        st->Gamepad.wButtons &= (WORD)~g_injectMask;          // force a release edge
        g_injectPhase = 2;
        g_injectPolls = 0;
    } else if (g_injectPhase >= 2) {
        st->Gamepad.wButtons |= g_injectMask;                  // then press
        if (++g_injectPolls >= 3) { g_injectPhase = 0; g_injectMask = 0; }
    }
}
static std::atomic<bool> g_botBuffer{false};
void SetBotBuffer(bool on) { g_botBuffer = on; }
static DWORD Captured(DWORD idx, DWORD phys, XINPUT_STATE* st, DWORD r) {
    // scripted testing with no controller awake: the game stops reading input once pad 1 disconnects, so keep a
    // neutral virtual pad plugged in from the first script on (never for normal play)
    if (phys == 0 && st && r != ERROR_SUCCESS && g_virtual && !bot::Running()) {
        static bool logged = false;
        if (!logged) { logged = true; Log("ibuf: virtual pad active (no controller connected)"); }
        memset(st, 0, sizeof(*st));
        st->dwPacketNumber = 1;
        return ERROR_SUCCESS;
    }
    uint16_t botBtn;
    if (phys == 0 && st && (g_allowed || g_botMenus) && bot::Override(botBtn)) {
        // scripted test input replaces the pad completely (also works with no pad connected)
        static DWORD packet = 1;
        memset(&st->Gamepad, 0, sizeof(st->Gamepad));
        st->Gamepad.wButtons = botBtn & ~0x0C00;
        st->Gamepad.bLeftTrigger = (botBtn & 0x0400) ? 255 : 0;
        st->Gamepad.bRightTrigger = (botBtn & 0x0800) ? 255 : 0;
        static uint16_t last = 0;
        if (botBtn != last) { packet++; last = botBtn; }
        st->dwPacketNumber = packet;
        ReportPad(idx, true, &st->Gamepad);                 // the mod's own menus read the scripted pad like a real one ...
        if (Swallow(idx, st)) return ERROR_SUCCESS;         // ... and the game does not see it meanwhile
        {
            static WORD prevB = 0;
            WORD b = st->Gamepad.wButtons;
            WORD pr = (WORD)(b & ~prevB & kMask);
            if (pr) RecordPress((uint32_t)pr | ((uint32_t)(b & 0x000F) << 16));
            prevB = b;
        }
        if (g_botBuffer) Extend(st);
        return ERROR_SUCCESS;
    }
    static bool loggedPad[4] = {}, loggedNone = false, loggedPress[4] = {};
    if (idx < 4 && r == ERROR_SUCCESS && !loggedPad[idx]) { loggedPad[idx] = true; Log("ibuf: XInput pad %u connected", idx); }
    if (idx == 0 && r != ERROR_SUCCESS && !loggedNone) { loggedNone = true; Log("ibuf: XInput pad 0 not connected (keyboard/DirectInput device?)"); }
    if (idx < 4 && r == ERROR_SUCCESS && st && !loggedPress[idx] && (st->Gamepad.wButtons & kMask)) {
        loggedPress[idx] = true;
        Log("ibuf: first XInput button press seen on pad %u (%04X)", idx, st->Gamepad.wButtons);
    }
    if (r != ERROR_SUCCESS || !st || phys != 0) return r;
    {
        static WORD prevB = 0;
        WORD b = st->Gamepad.wButtons;
        WORD pr = (WORD)(b & ~prevB & kMask);
        if (pr) RecordPress((uint32_t)pr | ((uint32_t)(b & 0x000F) << 16));
        prevB = b;
    }
    Extend(st);
    return r;
}

void Init() {
    MH_STATUS s = MH_CreateHookApi(L"xinput9_1_0", "XInputGetState", (LPVOID)h_XGetState, (LPVOID*)&o_XGetState);
    MH_CreateHookApi(L"xinput9_1_0", "XInputGetCapabilities", (LPVOID)h_XGetCaps, (LPVOID*)&o_XGetCaps);
    if (s == MH_OK) s = MH_EnableHook(MH_ALL_HOOKS);
    g_status = s == MH_OK ? "XInput hooked (menus: all pads, buffer: pad 1)" : "XInput hook failed (" + std::to_string((int)s) + ")";
    Log("ibuf: %s", g_status.c_str());
}

std::string Status() { return g_status; }
int GameBufferSlot() { return g_slot.load(); }

std::vector<ProbeRow> Rows() {
    std::lock_guard<std::mutex> l(g_mtx);
    return std::vector<ProbeRow>(g_rows.rbegin(), g_rows.rend());
}

void OnTick(uint64_t tick, bool p1Valid, uint32_t flags, uintptr_t p1Obj, bool /*unused*/) {
    g_tick = tick;
    if (!p1Valid) return;
    bool busy = flags != 0;
    // game's own buffered-move slot: [obj+0xA20]+0x330, 0x80000000 = empty
    int slot = -1;
    uintptr_t ctrl = mem::ReadOr<uintptr_t>(p1Obj + 0xA20, 0);
    if (ctrl) {
        uint32_t v = mem::ReadOr<uint32_t>(ctrl + 0x330, 0x80000000u);
        slot = v == 0x80000000u ? -1 : (int)(v & 0x7FFFFFFF);
    }
    g_slot = slot;
    g_busy = busy;

    std::lock_guard<std::mutex> l(g_mtx);
    static uint64_t lastTick = 0;
    if (tick < lastTick) { g_eval.clear(); g_injectPhase = 0; g_injectMask = 0; }   // another fight
    lastTick = tick;
    std::vector<late::Press> during;
    const bool freeNow = g_late.Tick(tick, busy, slot >= 0, during);

    // resolve probe rows waiting to see whether the move came out
    for (size_t i = 0; i < g_eval.size();) {
        auto& e = g_eval[i];
        if (busy && tick > e.freeTick) e.row.cameOut = true;
        if (tick >= e.freeTick + 2 || e.row.cameOut) {
            g_rows.push_back(e.row);
            if (g_logVerbose) Log("ibuf probe: pressed %d frames early  came_out=%s  game_buffered=%s  our_buffer=%s  buttons=%04X",
                e.row.framesEarly, e.row.cameOut ? "yes" : "no", e.row.gameBuffered ? "yes" : "no",
                e.row.injected ? "re-pressed" : "-", e.row.buttons);
            while (g_rows.size() > 40) g_rows.pop_front();
            g_eval.erase(g_eval.begin() + i);
        } else ++i;
    }

    if (freeNow) {
        uint64_t newest = 0;
        for (auto& p : during) {
            newest = p.tick;
            const int early = (int)(tick - p.tick);
            if (g_probe && early <= 20) g_eval.push_back({ProbeRow{p.tick, early, false, p.gameHasIt, false, p.buttons}, tick});   // not presses made long before recovery
        }
        // extended buffer: only when the game did not buffer it itself
        const uint16_t again = g_enabled && slot < 0 ? late::Buffer::Again(during, tick, g_window) : 0;
        if (again) {
            g_injectMask = again;
            g_injectPhase = 1;
            g_injectArmTick = tick;
            Log("ibuf: re-pressing %04X on free tick %llu", again, (unsigned long long)tick);
            for (auto& e : g_eval) if (e.row.pressTick == newest) e.row.injected = true;
        }
    }
}

} // namespace ibuf
