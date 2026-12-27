// IJ2FrameLab - see playerselect.h
#include "playerselect.h"
#include "ij2.h"
#include "log.h"
#include "pickmodel.h"
#include "script.h"
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace psel {
using script::Hash;

// menu item and menu of the game's menu scripts (MenuScreen.mko; the native at rva D4FDD0 fills the menu)
struct Menu;
struct Item {
    const char* name; uint32_t function, pad0; int32_t text = 1, visible = 1, enabled = 1, category = 0;
    const char* description; Menu* menu; int32_t index = -1, selectable = 1, z0 = 0, textD = 1;
    uint64_t z1[3] = {};
};
struct Menu { const char* name; Item** items; int32_t count, z0; void* z1; void* parent; int32_t from, title; };
static_assert(sizeof(Item) == 88 && sizeof(Menu) == 48, "layout of the game's menu structures");

static const uint32_t kPlayerSelect = Hash("GoToOfflinePracticePlayerSelect");
static const uint32_t kExit = Hash("TryScreenExit");
static const uint32_t kMenuScript = Hash("SetMainMenuSelected");   // a function of MenuScreen.mko that the pause menu uses
static const int kRows = 3;
static const struct { const char* key; const wchar_t* text; uint32_t id; } kRow[kRows] = {   // ids that are no function: without the mod the rows do nothing
    {"FL_CharacterSelect", L"CHARACTER SELECT", 0xF1AB0001u}, {"FL_ChangeCharacters", L"CHANGE CHARACTERS", 0xF1AB0002u}, {"FL_ChangeStage", L"CHANGE STAGE", 0xF1AB0003u}};

static Menu* g_menu = nullptr;            // never freed: the game may still show it when the mod is reloaded
static Item* g_item = nullptr;
static std::atomic<bool> g_in{false};
static bool g_back = false, g_pressA = false;
static std::atomic<int> g_open{0};
static std::mutex g_mtx;
static bool g_lockedChar[pick::kCharCount], g_hiddenChar[pick::kCharCount], g_lockedStage[pick::kStageCount];   // guarded by g_mtx

static void Build() {
    if (!g_menu) {
        g_menu = (Menu*)calloc(1, sizeof(Menu));
        g_item = (Item*)calloc(kRows, sizeof(Item));
        g_menu->items = (Item**)calloc(kRows, sizeof(Item*));
        g_menu->name = _strdup("FL_PlayerSelect");
        for (int i = 0; i < kRows; ++i) {
            g_item[i] = Item();
            g_item[i].name = _strdup(kRow[i].key); g_item[i].description = _strdup("DefaultDescription");
            g_item[i].menu = g_menu; g_item[i].index = i;
            g_menu->items[i] = &g_item[i];
        }
        g_menu->count = kRows; g_menu->from = -1; g_menu->title = 1;
    }
    for (int i = 0; i < kRows; ++i) g_item[i].function = kRow[i].id;
}
static void ReadLocks() {
    const uint64_t gi = ij2::GameInfo();
    auto s = [](const char* p) { return (uint64_t)(uintptr_t)p; };
    std::lock_guard<std::mutex> l(g_mtx);
    std::string locked, hidden;
    for (int i = 0; i < pick::kCharCount; ++i) {
        g_lockedChar[i] = (int)script::Call(0x0B073376, {0, s(pick::GameChar(pick::kChars[i].id).c_str())}) != 0;
        g_hiddenChar[i] = (int)script::Call(0xD32280DC, {gi, s(pick::GameChar(pick::kChars[i].id).c_str())}) != 0;
        if (g_lockedChar[i]) locked += std::string(" ") + pick::kChars[i].name + ",";
        if (g_hiddenChar[i]) hidden += std::string(" ") + pick::kChars[i].name + ",";
    }
    for (int i = 0; i < pick::kStageCount; ++i) {
        g_lockedStage[i] = (int)script::Call(0x3AC66963, {gi, (uint64_t)-1, s(pick::kStages[i].id)}) != 0;
        if (g_lockedStage[i]) locked += std::string(" ") + pick::kStages[i].name + ",";
    }
    Log("psel: locked:%s hidden:%s", locked.empty() ? " none," : locked.c_str(), hidden.empty() ? " none" : hidden.c_str());
}
void Locks(bool* lc, bool* hc, bool* ls) {
    std::lock_guard<std::mutex> l(g_mtx);
    memcpy(lc, g_lockedChar, sizeof(g_lockedChar)); memcpy(hc, g_hiddenChar, sizeof(g_hiddenChar)); memcpy(ls, g_lockedStage, sizeof(g_lockedStage));
}

bool Row(uint32_t f) {
    if (g_back) {
        g_back = false; g_in = false;
        Build();                                              // the rows' own functions again
        return script::Run(Hash("ReturnBackMenu"), {}, kMenuScript);
    }
    if (f == kPlayerSelect && !g_in) {
        Build();
        ReadLocks();
        if (!script::Run(Hash("AdvanceMenu_MenuP"), {(uint64_t)(uintptr_t)g_menu}, kMenuScript)) return false;   // PLAYER SELECT as the game has it
        g_in = true;
        Log("psel: submenu opened");
        return true;
    }
    if (!g_in) return false;
    if (f == kRow[0].id) return script::Run(kPlayerSelect, {});      // asks first, as ever; CANCEL comes back to the submenu
    if (f == kRow[1].id) { g_open = 1; return true; }
    if (f == kRow[2].id) { g_open = 2; return true; }
    return false;
}
const wchar_t* OnTextKey(const char* key) {
    if (!key || key[0] != 'F' || key[1] != 'L' || key[2] != '_') return nullptr;
    for (auto& r : kRow) if (!strcmp(key, r.key)) return r.text;
    return nullptr;
}
bool InSubmenu() { return g_in; }
static bool InLoop() { return script::Running(Hash("PauseMenuLoop")); }   // not in the question that CHARACTER SELECT asks
bool GoBack() {
    if (!g_in || g_back || !InLoop()) return false;
    g_back = g_pressA = true;
    for (int i = 0; i < kRows; ++i) g_item[i].function = kExit;   // the one row the menu starts without its "accept" sound
    return true;
}
bool BackPending() { if (!g_pressA || !InLoop()) return false; g_pressA = false; return true; }
void Closed() { g_in = false; g_back = g_pressA = false; }
Open TakeOpen() { return (Open)g_open.exchange(0); }

}
