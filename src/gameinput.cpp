// IJ2FrameLab - see gameinput.h
#include "gameinput.h"
#include "MinHook.h"
#include "log.h"
#include "memory.h"
#include "recmix.h"
#include "resetmodel.h"
#include <atomic>
#include <cstring>
#include <mutex>
#include <windows.h>

namespace gin {
using glyph::Button;
using glyph::Family;

// ---- layout (Injustice2.exe, Dec 2026 Steam build): controller record of 2B8 bytes, +00 index (-1 = unused), +1C held now, +2C held last tick
static const uintptr_t kRecord = 0x2B8, kNow = 0x1C, kLast = 0x2C;
static uintptr_t g_records = 0;

// The device used last: a weak pointer in the input system; locked, it is an object whose method 9 turns "[A]" into its own symbol.
struct Shared { uintptr_t object = 0, count = 0; };
struct WString { union { wchar_t small[8]; wchar_t* big; }; size_t size, room; };   // std::wstring of the game's compiler
typedef Shared* (*LastDeviceFn)(uintptr_t system, Shared* out);
typedef Shared* (*LockFn)(Shared* weak, Shared* out);
typedef char (*SymbolFn)(uintptr_t device, WString* token, WString* out);
typedef void (*FreeFn)(void* p, size_t n, size_t each);
static LastDeviceFn g_last = nullptr;
static LockFn g_lock = nullptr;
static FreeFn g_free = nullptr;
static uintptr_t g_system = 0;

static std::atomic<bool> g_ready{false}, g_capture{false};
static std::atomic<uint32_t> g_held{0};
static bool g_drain[kDevices] = {}, g_noUp[kDevices] = {};   // game thread
static std::mutex g_mtx;                            // below
static Family g_family = Family::Xbox;
static std::string g_label[(int)Button::Count];
static std::atomic<int> g_changes{0};

// Which keys apply is a stack of screens in the game (0, 1, 5: the keys of the fight, 2, 3, 6: those of the menus, 4: a replay). A screen puts itself on
// top when it opens and takes the top off when it closes; the pause menu is still with the fight, AI OPTIONS is a 2.
constexpr int kWatching = 4;
struct Screen { int kind = 2; bool on = false; };
typedef void (*ScreenFn)(Screen*);
static ScreenFn g_push = nullptr, g_pop = nullptr;
static Screen g_screen, g_fight{0};                 // game thread
static std::atomic<bool> g_menuKeys{false}, g_onTop{false}, g_fightKeys{false}, g_fightOn{false};
static int (*g_top)() = nullptr;                    // the kind on top
static int g_triggerKey[2] = {};                    // under g_mtx: the keys that LT and RT are on in the fight, 0 = the last device is no keyboard
static std::atomic<uint32_t> g_triggers{0};

static uintptr_t Call(uintptr_t at) { uint8_t b[5]; int32_t r; if (!mem::ReadRaw(at, b, 5) || b[0] != 0xE8) return 0; memcpy(&r, b + 1, 4); return at + 5 + r; }

// Method 9 of a pad: FA82E0. It turns the token of a function into that of the button it is on. Two tokens of our own become the triggers themselves.
static SymbolFn o_PadSymbol = nullptr;
static char h_PadSymbol(uintptr_t device, WString* token, WString* out) {
    if (token->size == 8 && token->room >= 8 && !wmemcmp(token->big, L"[Real", 5)) {
        wmemcpy(out->room >= 8 ? out->big : out->small, token->big[5] == L'R' ? L"[RTRIG]" : L"[LTRIG]", 8);
        out->size = 7;
        return 1;
    }
    return o_PadSymbol(device, token, out);
}
const wchar_t* Trigger(bool right) {
    const Family f = Current();
    if (f == Family::PlayStation) return right ? L"[PS4_R2]" : L"[PS4_L2]";
    if (f == Family::Keyboard || !o_PadSymbol) return right ? L"[RTRIG]" : L"[LTRIG]";
    return right ? L"[RealRT]" : L"[RealLT]";
}

bool Init(uintptr_t controllers) {
    // the function that redraws the "choose character" stick symbol on the select screen: it does all of it in a row
    const uintptr_t f = mem::FindPattern("48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 68 A1 48 81 EC 00 01 00 00 48 C7 44 24 48 FE FF FF FF 48 89 58 10 48 89 70 18 48 89 78 20 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 27 4C 8B F1 48 8D 55 97 48 8D 0D");
    int32_t rel = 0;
    if (f && mem::Read(f + 0x44, rel)) g_system = f + 0x48 + rel;
    if (f) { g_last = (LastDeviceFn)Call(f + 0x48); g_lock = (LockFn)Call(f + 0x55); g_free = (FreeFn)Call(f + 0x283); }
    if (!f || !g_last || !g_lock || !g_free || !controllers) { Log("input: the game's device functions were not found - the prompts stay those of an Xbox pad"); return false; }
    g_push = (ScreenFn)mem::FindPattern("40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 50 48 89 74 24 58 48 8B F9 48 8D 15 ? ? ? ? 48 8B 0D ? ? ? ? E8 ? ? ? ? 8B 07 89 44 24");
    g_pop = (ScreenFn)mem::FindPattern("40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48 48 89 74 24 50 48 8B F1 48 8D 15 ? ? ? ? 48 8B 0D ? ? ? ? E8 ? ? ? ? E8");
    if (!g_push || !g_pop) { g_push = g_pop = nullptr; Log("input: the game's switch between fight and menu keys was not found"); }
    if (const uintptr_t s = mem::FindPattern("48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 49 8B E8 4C 8B F2 48 8B F1 E8 ? ? ? ? 49 8B D6 48 8B C8 48 8B 38 E8 ? ? ? ? 48 8B D8 48 3B C7 74 32")) {
        g_top = (int (*)())Call(s + 0x81);
        if (MH_CreateHook((void*)s, (void*)h_PadSymbol, (void**)&o_PadSymbol) == MH_OK) MH_EnableHook((void*)s); else o_PadSymbol = nullptr;
    }
    if (!o_PadSymbol) Log("input: a pad's symbols were not found - the triggers may show what is on them");
    g_records = controllers;
    g_ready = true;
    Log("input: device system at rva %llX, controllers at rva %llX", (unsigned long long)(g_system - mem::ModuleBase()), (unsigned long long)(g_records - mem::ModuleBase()));
    return true;
}
bool Available() { return g_ready; }

static void Release(Shared& s, bool strong) {       // what std::shared_ptr / std::weak_ptr do when they go away
    if (!s.count) return;
    void** vt = *(void***)s.count;
    if (!strong || InterlockedDecrement((volatile LONG*)(s.count + 8)) == 0) {
        if (strong) ((void (*)(uintptr_t))vt[0])(s.count);
        if (InterlockedDecrement((volatile LONG*)(s.count + 12)) == 0) ((void (*)(uintptr_t))vt[1])(s.count);
    }
    s = Shared();
}
static std::string Symbol(uintptr_t device, const wchar_t* token) {
    WString in{}, out{};
    wchar_t buf[16];
    wcsncpy(buf, token, 15); buf[15] = 0;
    in.size = wcslen(buf); in.room = in.size < 8 ? 7 : 15;
    if (in.size < 8) wcscpy(in.small, buf); else in.big = buf;
    out.room = 7;
    ((SymbolFn)(*(void***)device)[9])(device, &in, &out);
    const wchar_t* w = out.room >= 8 ? out.big : out.small;
    std::string s;
    for (size_t i = 0; i < out.size && i < 64; ++i) s += w[i] < 0x7F ? (char)w[i] : '?';
    if (out.room >= 8) g_free(out.big, out.room + 1, 2);
    return s;
}
static void AskDevice() {
    Shared weak, dev;
    g_lock(g_last(g_system, &weak), &dev);
    Release(weak, false);
    if (!dev.object) { Release(dev, true); return; }
    const std::string a = Symbol(dev.object, L"[A]");
    const Family f = glyph::FamilyOf(a);
    std::string label[(int)Button::Count], all;
    static const wchar_t* const token[] = {L"[A]", L"[B]", L"[X]", L"[Y]", L"[LSH]", L"[RSH]", L"[LThumb]", L"[RThumb]", L"[Select]"};
    for (int i = 0; i < (int)Button::Count; ++i) {
        if (f == Family::Keyboard) { const std::string t = Symbol(dev.object, token[i]); label[i] = glyph::KeyLabel(t); all += t + " "; }
        else label[i] = glyph::PadLabel(f, (Button)i);
    }
    const int trigger[2] = {f == Family::Keyboard ? glyph::KeyCode(Symbol(dev.object, L"[LTRIG]")) : 0, f == Family::Keyboard ? glyph::KeyCode(Symbol(dev.object, L"[RTRIG]")) : 0};
    Release(dev, true);
    // recording and playing have keys of their own: the sticks have none on a keyboard
    if (f == Family::Keyboard) { label[(int)Button::L3] = "F9"; label[(int)Button::R3] = "F10"; }
    std::lock_guard<std::mutex> l(g_mtx);
    g_triggerKey[0] = trigger[0]; g_triggerKey[1] = trigger[1];
    bool same = f == g_family;
    for (int i = 0; i < (int)Button::Count; ++i) same = same && label[i] == g_label[i];
    if (same) return;
    g_family = f;
    for (int i = 0; i < (int)Button::Count; ++i) g_label[i] = label[i];
    ++g_changes;
    Log("input: prompts now for %s (A is '%s'%s%s)", f == Family::Keyboard ? "the keyboard" : f == Family::PlayStation ? "a PlayStation pad" : "an Xbox pad", a.c_str(), all.empty() ? "" : "; ", all.c_str());
}

void GameThread() {
    if (!g_ready) return;
    if (g_push && g_menuKeys != g_onTop) { const bool on = g_menuKeys; (on ? g_push : g_pop)(&g_screen); g_onTop = on; }
    if (g_push && g_fightKeys != g_fightOn) { const bool on = g_fightKeys; (on ? g_push : g_pop)(&g_fight); g_fightOn = on; }
    // a replay goes with keys like those of the menus, and has none for LT and RT: then the keys count that they are on in the fight, as its prompts say
    uint32_t t = 0;
    if (g_top && !g_menuKeys && g_top() == kWatching) {
        int key[2]; { std::lock_guard<std::mutex> l(g_mtx); key[0] = g_triggerKey[0]; key[1] = g_triggerKey[1]; }
        DWORD pid = 0;
        if (key[0] || key[1]) GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == GetCurrentProcessId()) for (int i = 0; i < 2; ++i) if (key[i] && (GetAsyncKeyState(key[i]) & 0x8000)) t |= i ? kRT : kLT;
    }
    g_triggers = t;
    const bool capture = g_capture;
    uint32_t held = 0;
    for (int i = 0; i < kDevices; ++i) {
        const uintptr_t r = g_records + i * kRecord;
        if (mem::ReadOr<int>(r, -1) == -1) continue;
        const uint32_t w = mem::ReadOr<uint32_t>(r + kNow, 0);
        held |= w;
        if (capture) g_drain[i] = true;
        else if (g_drain[i] && !w) g_drain[i] = false;
        if (g_noUp[i]) {
            const uint32_t now = resetm::WithoutUp(w), last = mem::ReadOr<uint32_t>(r + kLast, 0);
            if (now == w) g_noUp[i] = false;
            else { mem::Write(r + kNow, now); mem::Write(r + kLast, resetm::WithoutUp(last)); }
        }
        if (g_drain[i] && (w || mem::ReadOr<uint32_t>(r + kLast, 0))) { mem::Write(r + kNow, (uint32_t)0); mem::Write(r + kLast, (uint32_t)0); }
    }
    g_held = (held & ~(rmix::kUL | rmix::kUR | rmix::kDL | rmix::kDR)) | (rmix::Plain(held) & rmix::kDirs);
    static ULONGLONG next = 0;
    const ULONGLONG now = GetTickCount64();
    if (now >= next) { next = now + 60; AskDevice(); }
}
void Shutdown() {
    g_menuKeys = g_fightKeys = false;
    for (int i = 0; i < 30 && (g_onTop || g_fightOn); ++i) Sleep(10);   // the game thread takes our screen off the stack on its next tick
    g_ready = false; g_capture = false;
}

uint32_t Held() { return g_held; }
void MuteUp() {
    uint32_t w[kDevices];
    Words(w);
    for (int i = 0; i < kDevices; ++i) g_noUp[i] = resetm::WithoutUp(w[i]) != w[i];
}
void Words(uint32_t (&w)[kDevices]) {
    for (int i = 0; i < kDevices; ++i) {
        const uintptr_t r = g_records + i * kRecord;
        w[i] = g_ready && mem::ReadOr<int>(r, -1) != -1 ? mem::ReadOr<uint32_t>(r + kNow, 0) : 0;
    }
}
void SetCapture(bool on) { g_capture = on; }
void SetMenuKeys(bool on) { g_menuKeys = on; }
void SetFightKeys(bool on) { g_fightKeys = on; }
uint32_t KeyTriggers() { return g_triggers; }
Family Current() { std::lock_guard<std::mutex> l(g_mtx); return g_family; }
std::string Label(Button b) {
    std::lock_guard<std::mutex> l(g_mtx);
    const std::string& s = g_label[(int)b];
    return s.empty() ? glyph::PadLabel(g_family == Family::Keyboard ? Family::Xbox : g_family, b) : s;
}
int Changes() { return g_changes; }

}
