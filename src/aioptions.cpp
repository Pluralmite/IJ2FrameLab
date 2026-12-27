// IJ2FrameLab - see aioptions.h
#include "aioptions.h"
#include "aimodel.h"
#include "config.h"
#include "dummyrec.h"
#include "gameinput.h"
#include "log.h"
#include "memory.h"
#include "quickload.h"
#include "MinHook.h"
#include <atomic>
#include <cstring>
#include <string>
#include <windows.h>

namespace aiopt {
using glyph::Button;
using rmix::kSlots;

// ---- the panel (UI class of ui_i_PracticeOptions, Dec 2026 Steam build): +E8 its list, list +28 number of rows. All of it is called by the
// script function AIOptions (PauseMenu.mko) on the game thread: build (rows, names, values, locks), then once per frame right / left / cancel /
// accept / default. The functions behind the script's calls are found through the game's table of script functions {hash, 1, address}.
typedef void (*NumFn)(uintptr_t screen, int rows);
typedef void (*TextFn)(uintptr_t screen, int row, const wchar_t* text);
typedef void (*LockFn)(uintptr_t screen, int row, int locked);
typedef int (*GetRowFn)(uintptr_t screen);
typedef void (*SetRowFn)(uintptr_t screen, int row);
typedef int (*StepFn)(uintptr_t info, int player, int option);
typedef void (*DefaultsFn)(uintptr_t info);
typedef int (*PressedFn)(uintptr_t input, uint32_t button);
typedef void (*RootMenuFn)(uintptr_t screen);
typedef uintptr_t (*RootFn)(uintptr_t screen);
typedef void (*PutFn)(uintptr_t root, const char* path, const void* text, int, void* holder, void*, void*);   // text: wchar_t* or a formatted text
typedef const wchar_t* (*LocalizeFn)(const char* section, const char* key, const wchar_t* fallback);
typedef void* (*NewTextFn)(void* text);
typedef void (*FormatFn)(void* text, const wchar_t* format, ...);
typedef void (*FreeTextFn)(void* text);

static NumFn o_Num = nullptr;
static TextFn o_Name = nullptr, o_Value = nullptr;
static LockFn o_Lock = nullptr;
static GetRowFn o_GetRow = nullptr;
static StepFn o_Next = nullptr, o_Prev = nullptr, f_Get = nullptr;
static DefaultsFn o_Defaults = nullptr;
static PressedFn o_Pressed = nullptr;
static RootMenuFn o_RootMenu = nullptr;
static SetRowFn f_SetRow = nullptr;
static RootFn f_Root = nullptr;
static PutFn f_PutText = nullptr, f_PutFormatted = nullptr;
static LocalizeFn f_Localize = nullptr;
static NewTextFn f_NewText = nullptr;
static FormatFn f_Format = nullptr;
static FreeTextFn f_FreeText = nullptr;
static uintptr_t g_scriptGetRow = 0;       // the script's way to GetRow; the panel's own calls need the true row

struct Patch { uintptr_t at = 0; uint8_t was = 0, is = 0; };
static Patch g_patch[9];
static int g_patches = 0;

static std::atomic<bool> g_ready{false}, g_allowed{false}, g_save{false}, g_down{false};

// ---- game thread
static struct {
    uintptr_t screen = 0;                  // 0 = AI OPTIONS is not open (or without our rows)
    int page = 1;                          // 1 AI OPTIONS, 2 the slots
    int row = 0;                           // of ours, for the change that follows
    bool skip = false;                     // the script's next value change is not for it
    bool leave = false;                    // tell the script that ACCEPT was pressed
    bool dirty = false;
    int changes = -1;                      // gin::Changes() the texts were made for
    int greyed[2] = {-1, -1};              // RANDOM and PAUSE, -1 not set yet
    int confirm = -1;                      // slot whose deletion waits for the second press
    std::wstring name[aim::kGameRows], value[aim::kGameRows];   // what the game wrote into its rows
    bool lock[aim::kGameRows] = {};
    aim::Mode mode0;                       // for CANCEL
    rmix::Gap gap0 = rmix::Gap::Random;
} P;

static std::wstring Wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
static aim::Mode ModeNow() { return {drec::RandomOn(), drec::GetOptions().when}; }
static void SetMode(aim::Mode m) {
    drec::Options o = drec::GetOptions();
    if (o.when != m.when) { o.when = m.when; drec::SetOptions(o); }
    drec::SetRandom(m.on);
}
static bool Ours(uintptr_t screen) { return P.screen && screen == P.screen; }

static void Name(int row, std::string s) {
    if (!s.empty() && !P.name[0].empty() && P.name[0].back() == L':') s += ":";   // as the game writes its own
    o_Name(P.screen, row, Wide(s).c_str());
}
static void Value(int row, const std::string& s) { o_Value(P.screen, row, Wide(s).c_str()); }

static void FillMain() {
    const aim::Mode m = ModeNow();
    int filled = 0;
    for (int i = 0; i < kSlots; ++i) filled += drec::GetSlot(i).filled;
    Name(aim::kRandom, "RANDOM RECORDINGS"); Value(aim::kRandom, aim::ModeText(m));
    Name(aim::kPause, "PAUSE BETWEEN RECORDINGS"); Value(aim::kPause, aim::GapText(drec::GetOptions().gap));
    Name(aim::kEdit, "EDIT RECORDINGS"); Value(aim::kEdit, std::to_string(filled) + " OF " + std::to_string(kSlots));
    if (P.greyed[0] < 0) o_Lock(P.screen, aim::kEdit, 0);
    const bool can = drec::EnemyTypeOk();
    const int grey[2] = {!can, !can || !aim::PauseUsed(m)};
    for (int i = 0; i < 2; ++i) if (P.greyed[i] != grey[i]) { P.greyed[i] = grey[i]; o_Lock(P.screen, aim::kRandom + i, grey[i]); }   // only when it changes: it also takes the cursor off the row
}
static void FillList() {
    const drec::Options o = drec::GetOptions();
    static const char* const show[] = {"AFTERWARDS", "RIGHT AWAY", "NEVER"};
    Name(aim::kReset, "RESET BETWEEN RECORDINGS"); Value(aim::kReset, o.reset ? "ON" : "OFF");
    Name(aim::kShow, "SHOW WHAT PLAYED"); Value(aim::kShow, show[(int)o.show % 3]);
    for (int i = 0; i < kSlots; ++i) {
        const drec::Slot s = drec::GetSlot(i);
        Name(aim::kSlot1 + i, aim::SlotName(i, s.filled ? s.what : ""));
        Value(aim::kSlot1 + i, P.confirm == i ? "PRESS " + gin::Label(Button::Y) + " AGAIN TO DELETE" : aim::SlotText(s.filled, s.mix, s.chance));
    }
    const drec::View v = drec::GetView();
    auto key = [](const std::string& k) { return k[0] == 'F' && gin::Current() != glyph::Family::Keyboard ? k + " KEY" : k; };   // no pad button: only the keyboard
    Name(aim::kRecBtn, "RECORD BUTTON"); Value(aim::kRecBtn, key(v.recKey));
    Name(aim::kPlayBtn, "PLAY / STOP BUTTON"); Value(aim::kPlayBtn, key(v.playKey));
}

// ---- title and button prompts. The game turns "[X]" into the symbol of the device in use, also when that changes, and a mouse click on it
// into the button - for A, B, X and Y only.
static void Title(const wchar_t* t) { if (const uintptr_t r = f_Root(P.screen)) f_PutText(r, "aiOptions.Title.Text", t, 0, nullptr, nullptr, nullptr); }
static void Prompts(bool list) {
    const uintptr_t r = f_Root(P.screen);
    if (!r) return;
    alignas(16) uint8_t text[0x40] = {};
    f_NewText(text);
    if (list) f_Format(text, L"[A] TRY IT   [X] RECORD   [Y] DELETE   [B] BACK");
    else f_Format(text, f_Localize("Practice", "AIOptionsNavButtons", nullptr), "[A]", "[B]", "[Y]");   // its %s take char*
    f_PutFormatted(r, "aiOptions.navText.text", text, 0, (void*)(P.screen + 0x78), nullptr, nullptr);
    f_FreeText(text);
}

static void ToList() {
    P.page = 2; P.confirm = -1;
    o_Num(P.screen, aim::kListRows);
    Title((L"RECORDINGS  -  " + Wide(drec::DummyName())).c_str());
    Prompts(true);
    for (int i = 0; i < aim::kListRows; ++i) o_Lock(P.screen, i, 0);
    FillList();
    f_SetRow(P.screen, aim::kSlot1);
    for (int i = aim::kListRows; i < aim::kRows; ++i) { o_Name(P.screen, i, L""); o_Value(P.screen, i, L""); o_Lock(P.screen, i, 1); }
    Log("aiopt: slot list opened");
}
static void ToMain() {
    P.page = 1; P.confirm = P.greyed[0] = P.greyed[1] = -1;
    o_Num(P.screen, aim::kRows);
    Title(f_Localize("Pause", "AIOptions", nullptr));
    Prompts(false);
    for (int i = 0; i < aim::kGameRows; ++i) { o_Name(P.screen, i, P.name[i].c_str()); o_Value(P.screen, i, P.value[i].c_str()); }
    FillMain();
    f_SetRow(P.screen, aim::kEdit);
    for (int i = 0; i < aim::kGameRows; ++i) o_Lock(P.screen, i, P.lock[i]);
}

// one step left or right on the row the cursor is on
static void Change(int row, int dir) {
    P.confirm = -1;
    drec::Options o = drec::GetOptions();
    if (P.page == 1) {
        if (row == aim::kRandom) { SetMode(aim::NextMode(ModeNow(), dir)); g_save = true; }
        else if (row == aim::kPause) { o.gap = (rmix::Gap)(((int)o.gap + 4 + dir) % 4); drec::SetOptions(o); g_save = true; }
        else if (row == aim::kEdit && dir > 0) { ToList(); return; }
        FillMain();
        return;
    }
    if (row == aim::kReset) { o.reset = !o.reset; drec::SetOptions(o); g_save = true; }
    else if (row >= aim::kSlot1 && row < aim::kShow) {
        drec::Slot s = drec::GetSlot(row - aim::kSlot1);
        if (s.filled) { aim::NextSlot(s.mix, s.chance, dir); drec::SetMix(row - aim::kSlot1, s.mix); drec::SetChance(row - aim::kSlot1, s.chance); }
    } else if (row == aim::kShow) { o.show = (drec::Show)(((int)o.show + 3 + dir) % 3); drec::SetOptions(o); g_save = true; }
    else if (gin::Current() != glyph::Family::Keyboard) {   // F9 and F10 are fixed
        drec::Btn &b = row == aim::kRecBtn ? o.rec : o.play, other = row == aim::kRecBtn ? o.play : o.rec;
        const int n = (int)drec::Btn::Count;
        do b = (drec::Btn)(((int)b + n + dir) % n); while (b == other && b != drec::Btn::Off);
        drec::SetOptions(o); g_save = true;
    }
    FillList();
}
static void Leave(int slot, bool record) {   // close AI OPTIONS and the pause menu for a recording or a try
    if (record) drec::Record(slot); else drec::Play(slot);
    ToMain();
    P.leave = true;
}

// ---- hooks: building the panel
static void h_Num(uintptr_t screen, int rows) {
    P.screen = 0;
    const uintptr_t list = mem::ReadOr<uintptr_t>(screen + 0xE8, 0);
    const int room = list ? mem::ReadOr<int>(list + 0x28, 0) : 0;
    if (rows != aim::kGameRows || room < aim::kRows) { if (g_allowed) Log("aiopt: the panel has %d rows, %d asked for - our rows are left out this time", room, rows); o_Num(screen, rows); return; }
    if (!g_ready || g_down || !g_allowed || !drec::Available()) {   // the three rows stay empty and out of reach
        o_Num(screen, rows);
        for (int i = aim::kGameRows; i < aim::kRows; ++i) { o_Name(screen, i, L""); o_Value(screen, i, L""); o_Lock(screen, i, 1); }
        return;
    }
    P.screen = screen; P.page = 1; P.skip = P.leave = false; P.confirm = P.greyed[0] = P.greyed[1] = -1; P.changes = gin::Changes();
    for (int i = 0; i < aim::kGameRows; ++i) { P.name[i].clear(); P.value[i].clear(); P.lock[i] = false; }
    P.mode0 = ModeNow(); P.gap0 = drec::GetOptions().gap;
    o_Num(screen, aim::kRows);
    P.dirty = true;                          // ours are written when the game has written its own
}
static void h_Name(uintptr_t screen, int row, const wchar_t* text) {
    if (Ours(screen) && row >= 0 && row < aim::kGameRows) { P.name[row] = text ? text : L""; if (P.page == 2) return; }
    o_Name(screen, row, text);
}
static void h_Value(uintptr_t screen, int row, const wchar_t* text) {
    if (Ours(screen) && row >= 0 && row < aim::kGameRows) { P.value[row] = text ? text : L""; if (P.page == 2) return; if (row == 0) P.dirty = true; }   // ENEMY TYPE decides about ours too
    o_Value(screen, row, text);
}
static void h_Lock(uintptr_t screen, int row, int locked) {
    if (Ours(screen) && row >= 0 && row < aim::kGameRows) { P.lock[row] = locked != 0; if (P.page == 2) return; }
    o_Lock(screen, row, locked);
}
static void h_RootMenu(uintptr_t screen) { P.screen = 0; o_RootMenu(screen); }   // back in the pause menu

// ---- hooks: using it. On left / right the script asks for the row, changes that option, writes all values again and lights the arrow.
static int h_GetRow(uintptr_t screen) {
    const int row = o_GetRow(screen);
    const uintptr_t from = (uintptr_t)__builtin_return_address(0);
    if (!Ours(screen) || from < g_scriptGetRow || from > g_scriptGetRow + 0x80) return row;
    P.row = row;
    P.skip = P.page == 2 || row >= aim::kGameRows;
    return P.skip ? 0 : row;
}
static int Step(StepFn game, uintptr_t info, int player, int option, int dir) {
    if (!P.screen || !P.skip) return game(info, player, option);
    P.skip = false;
    Change(P.row, dir);
    return f_Get(info, player, option);
}
static int h_Next(uintptr_t info, int player, int option) { return Step(o_Next, info, player, option, +1); }
static int h_Prev(uintptr_t info, int player, int option) { return Step(o_Prev, info, player, option, -1); }
static void h_Defaults(uintptr_t info) {
    o_Defaults(info);
    if (!P.screen) return;
    drec::Options o = drec::GetOptions();
    o.gap = rmix::Gap::Random;
    drec::SetOptions(o); drec::SetRandom(false);
    g_save = true; P.dirty = true;
}
static int h_Pressed(uintptr_t input, uint32_t button) {
    if (button == gin::kA && !P.screen && ql::PressAccept()) return 1;
    int hit = o_Pressed(input, button);
    if (button == gin::kB && hit && !P.screen && ql::TakeBack()) return 0;
    if (!P.screen || !(button == gin::kA || button == gin::kB || button == gin::kY)) return hit;
    const int row = o_GetRow(P.screen);
    if (P.page == 1) {
        if (button == gin::kA && P.leave) { P.leave = false; return 1; }
        if (button == gin::kA && hit && row == aim::kEdit) { ToList(); return 0; }
        if (button == gin::kB && hit) { SetMode(P.mode0); drec::Options o = drec::GetOptions(); o.gap = P.gap0; drec::SetOptions(o); g_save = true; }
        return hit;
    }
    const int slot = row - aim::kSlot1;
    const bool onSlot = slot >= 0 && slot < kSlots, filled = onSlot && drec::GetSlot(slot).filled;
    if (button == gin::kB) {                 // the script asks for this one every frame: the buttons it does not know are looked at here too
        if (hit) ToMain();
        else if (onSlot && o_Pressed(input, gin::kX)) Leave(slot, true);
        else if (filled && o_Pressed(input, gin::kRB)) Leave(slot, false);
    } else if (button == gin::kA && hit) { if (onSlot) Leave(slot, !filled); else Change(row, +1); }   // try it; an empty one is recorded
    else if (button == gin::kY && hit && filled) {
        if (P.confirm == slot) { drec::Delete(slot); P.confirm = -1; } else P.confirm = slot;
        FillList();
    }
    return 0;
}

void GameThread(bool paused) {
    if (!P.screen) return;
    if (!paused || !g_allowed || g_down) {   // the fight goes on or the mod goes away
        if (g_down && paused) { if (P.page == 2) ToMain(); o_Num(P.screen, aim::kGameRows); }
        P.screen = 0;
        return;
    }
    if (P.changes != gin::Changes()) { P.changes = gin::Changes(); P.dirty = true; }
    if (P.page == 2 && P.confirm >= 0 && o_GetRow(P.screen) != aim::kSlot1 + P.confirm) { P.confirm = -1; P.dirty = true; }
    if (P.dirty) { P.dirty = false; if (P.page == 1) FillMain(); else FillList(); }
}
void Tick(bool offlinePractice) { g_allowed = offlinePractice; }
bool Available() { return g_ready; }
bool TakeSave() { return g_save.exchange(false); }

// ---- finding it all
static uintptr_t Branch(uintptr_t at) {      // where the call / jmp at `at` goes
    uint8_t b[5]; int32_t r;
    if (!mem::ReadRaw(at, b, 5) || (b[0] != 0xE8 && b[0] != 0xE9)) return 0;
    memcpy(&r, b + 1, 4);
    return at + 5 + r;
}
static bool WriteCode(uintptr_t at, uint8_t v) {
    DWORD old;
    if (!VirtualProtect((void*)at, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(volatile uint8_t*)at = v;
    VirtualProtect((void*)at, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void*)at, 1);
    return true;
}
bool InstallHooks() {
    // script function hash -> where in its wrapper the panel's function is called
    enum { Num, NameF, ValueF, Lock, GetRow, SetRow, Arrow, NextF, PrevF, Defaults, Pressed, RootMenu, kN };
    static const struct { uint32_t hash; int at; } want[kN] = {{3315500220u, 0x23}, {2596956565u, 0x27}, {3715666612u, 0x27}, {2361186827u, 0x27}, {1574289576u, 0x31}, {3963906616u, 0x23},
        {2769642805u, 0x23}, {1973666325u, 0x38}, {3734478529u, 0x38}, {754546173u, 0x20}, {1970019341u, 0x21}, {2112638863u, 0x20}};
    uintptr_t wrap[kN] = {}, fn[kN] = {};
    const uintptr_t lo = mem::ModuleBase(), hi = lo + mem::ModuleSize();
    for (uintptr_t p = lo; p < hi;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery((void*)p, &mi, sizeof(mi))) break;
        const uintptr_t a = (uintptr_t)mi.BaseAddress, b = a + mi.RegionSize < hi ? a + mi.RegionSize : hi;
        const DWORD pr = mi.Protect & 0xFF;
        if (mi.State == MEM_COMMIT && !(mi.Protect & PAGE_GUARD) && (pr == PAGE_READWRITE || pr == PAGE_WRITECOPY || pr == PAGE_READONLY))
            for (uintptr_t q = (a + 7) & ~(uintptr_t)7; q + 16 <= b; q += 8) {
                const uint32_t* w = (const uint32_t*)q;
                if (w[1] != 1) continue;
                const uintptr_t f = *(const uintptr_t*)(q + 8);
                if (f < lo || f >= hi) continue;
                for (int i = 0; i < kN; ++i) if (w[0] == want[i].hash && !wrap[i]) wrap[i] = f;
            }
        p = a + mi.RegionSize;
    }
    for (int i = 0; i < kN; ++i) {
        fn[i] = wrap[i] ? Branch(wrap[i] + want[i].at) : 0;
        if (!fn[i]) { Log("aiopt: script function %u not found - AI OPTIONS stays as it is (another game version?)", want[i].hash); return false; }
    }
    const uintptr_t init = mem::FindPattern("40 55 56 57 41 56 41 57 48 81 EC 90 00 00 00 48 C7 44 24 40 FE FF FF FF 48 89 9C 24 D0 00 00 00 4C 8B F1 E8");
    const uintptr_t clip = Branch(fn[Arrow] + 0x19), stopArrows = init ? Branch(init + 0xE3) : 0;
    f_Root = (RootFn)Branch(fn[NameF] + 0x52); f_PutText = (PutFn)Branch(fn[NameF] + 0x72); f_Get = (StepFn)Branch(fn[NextF] + 0x17);
    if (init) {
        f_NewText = (NewTextFn)Branch(init + 0x1D1); f_Localize = (LocalizeFn)Branch(init + 0x217); f_Format = (FormatFn)Branch(init + 0x22F);
        f_PutFormatted = (PutFn)Branch(init + 0x261); f_FreeText = (FreeTextFn)Branch(init + 0x4B2);
    }
    if (!init || !clip || !stopArrows || !f_Root || !f_PutText || !f_Get || !f_NewText || !f_Localize || !f_Format || !f_PutFormatted || !f_FreeText) { Log("aiopt: the panel's functions were not found - AI OPTIONS stays as it is"); return false; }
    // the highest row the panel's functions accept (cmp r, 0E), and the number of rows it is made with
    // (mov edx, 0F; the number of columns comes from it: lea r8d, [rdx - 0E])
    const struct { uintptr_t at; uint8_t was, is; int op; } p[] = {{init + 0xC8, 0xF2, 0xEF, 0x42}, {init + 0xC1, 0x0F, 0x12, 0xBA}, {fn[SetRow] + 0xC, 0x0E, 0x11, 0xFA}, {fn[Lock] + 0x10, 0x0E, 0x11, 0xFA}, {fn[NameF] + 0x26, 0x0E, 0x11, 0xFA},
        {fn[ValueF] + 0x26, 0x0E, 0x11, 0xFA}, {clip + 0x10, 0x0E, 0x11, 0xFA}, {stopArrows + 0x38, 0x0E, 0x11, 0xFB}, {stopArrows + 0xB3, 0x0F, 0x12, 0xFB}};
    for (auto& x : p) if (mem::ReadOr<uint8_t>(x.at, 0) != x.was || mem::ReadOr<uint8_t>(x.at - 1, 0) != x.op) { Log("aiopt: unexpected code at rva %llX - AI OPTIONS stays as it is", (unsigned long long)(x.at - lo)); return false; }
    f_SetRow = (SetRowFn)fn[SetRow];
    g_scriptGetRow = wrap[GetRow];
    const struct { uintptr_t f; void* to; void** orig; } h[] = {{fn[Num], (void*)h_Num, (void**)&o_Num}, {fn[NameF], (void*)h_Name, (void**)&o_Name}, {fn[ValueF], (void*)h_Value, (void**)&o_Value},
        {fn[Lock], (void*)h_Lock, (void**)&o_Lock}, {fn[GetRow], (void*)h_GetRow, (void**)&o_GetRow}, {fn[NextF], (void*)h_Next, (void**)&o_Next}, {fn[PrevF], (void*)h_Prev, (void**)&o_Prev},
        {fn[Defaults], (void*)h_Defaults, (void**)&o_Defaults}, {fn[Pressed], (void*)h_Pressed, (void**)&o_Pressed}, {fn[RootMenu], (void*)h_RootMenu, (void**)&o_RootMenu}};
    for (auto& x : h) if (MH_CreateHook((void*)x.f, x.to, x.orig) != MH_OK) { Log("aiopt: hook at rva %llX failed - AI OPTIONS stays as it is", (unsigned long long)(x.f - lo)); return false; }
    for (auto& x : h) MH_EnableHook((void*)x.f);
    for (auto& x : p) if (WriteCode(x.at, x.is)) { g_patch[g_patches].at = x.at; g_patch[g_patches].was = x.was; g_patch[g_patches++].is = x.is; }
    g_ready = true;
    Log("aiopt: rows for AI OPTIONS ready (panel init at rva %llX)", (unsigned long long)(init - lo));
    return true;
}
void Shutdown() {
    if (!g_ready) return;
    g_down = true;
    for (int i = 0; i < 30 && P.screen; ++i) Sleep(10);   // the game thread puts the panel back on its next tick
    for (int i = 0; i < g_patches; ++i) WriteCode(g_patch[i].at, g_patch[i].was);
    g_ready = false;
}

}
