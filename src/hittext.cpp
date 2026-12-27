#include "hittext.h"
#include "log.h"
#include "config.h"
#include "memory.h"
#include "ij2.h"
#include "MinHook.h"
#include "dummyrec.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

// How the game does it (rvas of the current version):
//   F460E0(bone, fighter, damage)       a hit: finds the place on the screen and the height ("MID"), then
//   F461F0(float xy[2], damage, type)   puts both into the next of ten cells of UIPracticeHUDScreen and plays their animation;
//   F5C890(screen, cell, type)          sets the type text of one cell, F69BB0(screen, cell) plays its animation (both are
//                                       queued for the UI thread). Used here a second time for the same cell.
namespace hittext {

typedef void (*ShowHitFn)(int bone, void* fighter, const wchar_t* damage);
typedef void (*ShowTextFn)(const float* xy, const wchar_t* damage, const wchar_t* type);
typedef void (*SetTypeFn)(uintptr_t screen, int cell, const wchar_t* text);
typedef void (*PlayFn)(uintptr_t screen, int cell);
static ShowHitFn o_ShowHit = nullptr;
static ShowTextFn o_ShowText = nullptr;
static SetTypeFn g_setType = nullptr;
static PlayFn g_play = nullptr;
static uintptr_t g_cellAt = 0, g_screenAt = 0, g_idxAt = 0, g_serialAt = 0, g_tableAt = 0;
static uintptr_t g_hitAddr = 0, g_textAddr = 0;
static bool g_ready = false;

static const ULONGLONG kFreshMs = 200;      // the text fades within a second: after this long it is played again with the advantage
struct Last { int cell = -1; std::wstring type; ULONGLONG at = 0; };
static Last g_last[2];                      // by the fighter who was hit
static void* g_hitNow = nullptr;            // game thread: the fighter of the hit being shown
struct Want { bool on = false; int defender = 0, value = 0; bool kd = false; };
static Want g_want;
static std::mutex g_mtx;
static bool g_down = false;

static bool ScreenAlive() {   // the same test the game makes before it touches the screen
    const uint32_t idx = mem::ReadOr<uint32_t>(g_idxAt, 0xFFFFFFFF);
    return idx < 0x1770 && mem::ReadOr<uint32_t>(g_tableAt + idx * 4ull, 0) == mem::ReadOr<uint32_t>(g_serialAt, 1) && mem::ReadOr<uintptr_t>(g_screenAt, 0);
}
static void h_ShowText(const float* xy, const wchar_t* damage, const wchar_t* type) {
    const int cell = mem::ReadOr<int>(g_cellAt, -1);
    const bool alive = ScreenAlive();
    o_ShowText(xy, damage, type);
    if (!alive || cell < 0 || cell > 9 || mem::ReadOr<int>(g_cellAt, -1) == cell) return;
    {
        std::lock_guard<std::mutex> l(g_mtx);
        for (Last& t : g_last) if (t.cell == cell) t.cell = -1;   // the ten cells go round: this one has a new text now
    }
    if (!g_hitNow) return;
    const int who = (uintptr_t)g_hitNow == ij2::GetObj(0) ? 0 : (uintptr_t)g_hitNow == ij2::GetObj(1) ? 1 : -1;
    if (who < 0 || !damage || !*damage) return;
    std::lock_guard<std::mutex> l(g_mtx);
    Last& t = g_last[who];
    t.cell = cell; t.at = GetTickCount64();
    t.type.assign(type ? type : L"", type ? wcsnlen(type, 40) : 0);
}
static void h_ShowHit(int bone, void* fighter, const wchar_t* damage) {
    void* const was = g_hitNow;
    g_hitNow = fighter;
    o_ShowHit(bone, fighter, damage);
    g_hitNow = was;
}

void Advantage(int attacker, int value, bool kd) {
    if (!g_ready || attacker < 0 || attacker > 1) return;
    std::lock_guard<std::mutex> l(g_mtx);
    g_want.on = true; g_want.defender = 1 - attacker; g_want.value = value; g_want.kd = kd;
}
void GameThread() {
    if (!g_ready) return;
    Want w;
    Last t;
    {
        std::lock_guard<std::mutex> l(g_mtx);
        if (!g_want.on || g_down) return;
        w = g_want;
        g_want.on = false;
        t = g_last[w.defender];
        g_last[w.defender].cell = -1;   // one advantage per hit text: a hit without a text must not reuse an old one
    }
    if (t.cell < 0 || !ScreenAlive()) return;
    wchar_t adv[24];
    swprintf(adv, 24, w.kd ? L"%+d KD" : L"%+d", w.value);
    const ULONGLONG age = GetTickCount64() - t.at;
    const uintptr_t screen = mem::ReadOr<uintptr_t>(g_screenAt, 0);
    g_setType(screen, t.cell, (t.type + L"    " + adv).c_str());
    if (age > kFreshMs) g_play(screen, t.cell);
    if (g_cfg.verboseLog) Log("hittext: P%d %ls, %llu ms after the hit", 2 - w.defender, adv, (unsigned long long)age);
}

static uintptr_t Rip(uintptr_t at, int disp, int len) { int32_t r = 0; return mem::ReadRaw(at + disp, &r, 4) ? at + len + r : 0; }
static bool Is(uintptr_t at, std::initializer_list<int> want) {
    uint8_t b[8];
    if (want.size() > sizeof(b) || !mem::ReadRaw(at, b, want.size())) return false;
    size_t i = 0;
    for (int w : want) if (b[i++] != w) return false;
    return true;
}
bool InstallHooks() {
    const uintptr_t hit = mem::FindPattern("48 89 5C 24 08 48 89 74 24 18 57 48 83 EC 40 48 8B DA 49 8B F8 8B D1 4C 8D 44 24 68 8B F1 48 8D 4C 24 20 E8");
    const uintptr_t txt = mem::FindPattern("40 57 48 83 EC 50 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 60 48 89 6C 24 68 48 89 74 24 70 49 8B F0 48 8B EA 48 8B F9 8B 05 ? ? ? ? 3D 70 17 00 00 0F 83");
    // inside F461F0: mov eax,[index] / lea rcx,[table] / mov eax,[serial] / mov rbx,[screen] / ... mov edx,[cell] / mov rcx,rbx / call set type
    const bool ok = hit && txt && Is(txt + 0x27, {0x8B, 0x05}) && Is(txt + 0x3B, {0x48, 0x8D, 0x0D}) && Is(txt + 0x42, {0x8B, 0x05}) && Is(txt + 0x52, {0x48, 0x8B, 0x1D}) &&
                    Is(txt + 0xBF, {0x8B, 0x15}) && Is(txt + 0xC5, {0x48, 0x8B, 0xCB, 0xE8}) && Is(txt + 0xEA, {0x48, 0x8B, 0xCB, 0xE8}) && Is(hit + 0xFA, {0xE8}) && Rip(hit + 0xFA, 1, 5) == txt;
    if (!ok) { Log("hittext: the hit text functions were not found - HIT TEXT ADVANTAGE is off (another game version?)"); return false; }
    g_idxAt = Rip(txt + 0x27, 2, 6); g_tableAt = Rip(txt + 0x3B, 3, 7); g_serialAt = Rip(txt + 0x42, 2, 6); g_screenAt = Rip(txt + 0x52, 3, 7);
    g_cellAt = Rip(txt + 0xBF, 2, 6); g_setType = (SetTypeFn)Rip(txt + 0xC8, 1, 5); g_play = (PlayFn)Rip(txt + 0xED, 1, 5);
    g_hitAddr = hit; g_textAddr = txt;
    if (MH_CreateHook((void*)hit, (void*)&h_ShowHit, (void**)&o_ShowHit) != MH_OK || MH_CreateHook((void*)txt, (void*)&h_ShowText, (void**)&o_ShowText) != MH_OK ||
        MH_EnableHook((void*)hit) != MH_OK || MH_EnableHook((void*)txt) != MH_OK) {
        Log("hittext: hook failed - HIT TEXT ADVANTAGE is off");
        return false;
    }
    g_ready = true;
    const uintptr_t mb = mem::ModuleBase();
    Log("hittext: hooks at rva %llX and %llX, cell counter %llX, set type %llX, play %llX", (unsigned long long)(hit - mb), (unsigned long long)(txt - mb), (unsigned long long)(g_cellAt - mb), (unsigned long long)((uintptr_t)g_setType - mb), (unsigned long long)((uintptr_t)g_play - mb));
    return true;
}
bool Available() { return g_ready && drec::Available(); }   // its tick comes from the dummy recordings' hook
void Shutdown() { std::lock_guard<std::mutex> l(g_mtx); g_down = true; }

}   // namespace hittext
