#include "pausemenu.h"
#include "pmpatch.h"
#include "memory.h"
#include "log.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace pm {

// ---- layout facts (PauseMenu.mko / MenuScreen.mko, Steam build of Dec 2026; see tools/practice/NOTES.md)
static const char kItemName[] = "FrameLab";       // name of our menu item (the string the patch writes)
static const uint32_t kItemHash = 0x890e186c;     // its callback: an empty script function
static const int kItemCount = pmpatch::kItemCount;   // practice menu items once patched
static const int kItemPos = pmpatch::kItemPos;       // our row
// menu item: +0x00 name (char*), +0x08 callback hash, +0x28 the menu it belongs to
// menu:      +0x08 items (item**), +0x10 count
// menu state (data of MenuScreen.mko): +0x58 current menu, +0x60 always -1, +0x6C cursor index
static const int kStateMenu = 0x58, kStateCursor = 0x6C;

enum class Block { Unknown, Searching, Original, Patched, Unsupported };
static std::atomic<Block> g_block{Block::Unknown};
static std::atomic<uintptr_t> g_blob{0};
static std::atomic<uintptr_t> g_keyPtr{0};        // where the game keeps our item's name (seen by the text lookup)
static std::atomic<bool> g_stop{false};
static uintptr_t g_state = 0;                     // menu state base, 0 = not located (render thread only)
static uintptr_t g_stateKey = 0;                  // the key pointer g_state was located with
static ULONGLONG g_nextSearch = 0, g_nextLocate = 0;
static int g_searches = 0;
static std::thread g_thread;
static std::mutex g_statusMtx;
static std::string g_status = "off";

static void SetStatus(const std::string& s) {
    std::lock_guard<std::mutex> l(g_statusMtx);
    if (s != g_status) { g_status = s; Log("pausemenu: %s", s.c_str()); }
}
bool RowUnavailable() { Block b = g_block.load(); return b == Block::Unsupported || (b == Block::Unknown && g_searches >= 20); }   // other version, or never found
const char* Status() {
    static thread_local std::string copy;
    std::lock_guard<std::mutex> l(g_statusMtx);
    copy = g_status;
    return copy.c_str();
}

// Calls fn(base, bytes, size) for every chunk of committed, private, read-write memory in [lo, hi). Memory is copied
// with ReadProcessMemory first, so a region that goes away mid-scan cannot crash the game. fn returns false to stop.
template <class Fn> static void ForEachHeapChunk(uintptr_t lo, uintptr_t hi, Fn fn) {
    static const size_t kChunk = 1 << 20;
    std::vector<uint8_t> buf(kChunk + 64);
    uintptr_t a = lo;
    MEMORY_BASIC_INFORMATION mbi{};
    while (a < hi && !g_stop && VirtualQuery((void*)a, &mbi, sizeof(mbi))) {
        uintptr_t rb = (uintptr_t)mbi.BaseAddress, re = rb + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && mbi.Protect == PAGE_READWRITE) {
            uintptr_t from = rb < lo ? lo : rb, to = re > hi ? hi : re;
            for (uintptr_t p = from; p < to && !g_stop; p += kChunk) {
                size_t n = (size_t)((to - p) < kChunk + 64 ? (to - p) : kChunk + 64);   // 64 bytes overlap into the next chunk
                if (!mem::ReadRaw(p, buf.data(), n)) {
                    n = (size_t)((to - p) < kChunk ? (to - p) : kChunk);
                    if (!mem::ReadRaw(p, buf.data(), n)) continue;
                }
                if (!fn(p, buf.data(), n)) return;
            }
        }
        if (re <= a) break;
        a = re;
    }
}

// ---- finding the script block (worker thread: the whole heap is a few GB)
static void SearchThread() {
    uint64_t h0, h1;
    memcpy(&h0, pmpatch::kHeader, 8);
    memcpy(&h1, pmpatch::kHeader + 8, 8);
    std::vector<uint8_t> blob(pmpatch::kBlobSize);
    uintptr_t found = 0;
    Block state = Block::Unsupported;
    bool sawHeader = false;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    ForEachHeapChunk((uintptr_t)si.lpMinimumApplicationAddress, (uintptr_t)si.lpMaximumApplicationAddress, [&](uintptr_t base, const uint8_t* b, size_t n) {
        for (size_t i = (16 - (base & 15)) & 15; i + 16 <= n && i < (1 << 20); i += 16) {   // the block is 16-byte aligned
            uint64_t v;
            memcpy(&v, b + i, 8);
            if (v != h0) continue;
            memcpy(&v, b + i + 8, 8);
            if (v != h1) continue;
            if (!mem::ReadRaw(base + i, blob.data(), blob.size())) continue;
            sawHeader = true;
            if (pmpatch::IsOriginal(blob.data())) { found = base + i; state = Block::Original; return false; }
            if (pmpatch::IsPatched(blob.data())) { found = base + i; state = Block::Patched; return false; }
        }
        return true;
    });
    if (g_stop) return;
    if (found) {
        g_blob = found;
        g_block = state;
        Log("pausemenu: block at %llX (%s)", (unsigned long long)found, state == Block::Patched ? "already patched" : "original");
        if (state == Block::Patched) SetStatus("patched");
    } else if (sawHeader) {
        g_block = Block::Unsupported;
        SetStatus("not patching (the game's pause-menu script is a different version)");
    } else {
        g_block = Block::Unknown;   // not loaded yet: Tick tries again later
    }
}

// ---- applying / restoring (the block's content is checked as a whole first, then the edits are written one by one
//      in an order that leaves the script valid after every single write)
static bool ReadBlob(std::vector<uint8_t>& out) {
    out.resize(pmpatch::kBlobSize);
    uintptr_t b = g_blob;
    return b && mem::ReadRaw(b, out.data(), out.size());
}
static bool WriteEdits(bool apply) {
    uintptr_t b = g_blob;
    const int n = pmpatch::EditCount();
    for (int k = 0; k < n; ++k) {
        pmpatch::EditView e = pmpatch::GetEdit(apply ? k : n - 1 - k);
        if (!mem::WriteRaw(b + e.off, apply ? e.newBytes : e.oldBytes, e.len)) return false;
    }
    return true;
}
static void Apply() {
    std::vector<uint8_t> cur;
    if (!ReadBlob(cur) || !pmpatch::IsOriginal(cur.data())) { g_block = Block::Unknown; g_blob = 0; return; }   // moved or changed: search again
    if (WriteEdits(true) && ReadBlob(cur) && pmpatch::IsPatched(cur.data())) { g_block = Block::Patched; SetStatus("patched"); }
    else { WriteEdits(false); g_block = Block::Unsupported; SetStatus("not patching (could not write the menu script)"); }
}
static void Restore() {
    std::vector<uint8_t> cur;
    if (!ReadBlob(cur) || !pmpatch::IsPatched(cur.data())) { g_block = Block::Unknown; g_blob = 0; return; }
    if (WriteEdits(false) && ReadBlob(cur) && pmpatch::IsOriginal(cur.data())) { g_block = Block::Original; SetStatus("restored"); }
    else Log("pausemenu: restore failed");
}

// ---- text for our row
const wchar_t* OnTextKey(const char* section, const char* key) {
    if (!key || key[0] != 'F' || strcmp(key, kItemName) != 0) return nullptr;
    (void)section;
    g_keyPtr = (uintptr_t)key;
    return L"FRAME LAB";
}

// ---- which row the cursor is on
static bool NameIsOurs(uintptr_t item) {
    char name[sizeof(kItemName)] = {};
    uintptr_t p = mem::ReadOr<uintptr_t>(item, 0);
    return p && mem::ReadRaw(p, name, sizeof(name)) && memcmp(name, kItemName, sizeof(kItemName)) == 0;
}
static bool MenuIsOurs(uintptr_t menu) {
    if (!menu || mem::ReadOr<int>(menu + 0x10, 0) != kItemCount) return false;
    uintptr_t items = mem::ReadOr<uintptr_t>(menu + 8, 0);
    return items && NameIsOurs(mem::ReadOr<uintptr_t>(items + kItemPos * 8, 0));
}
bool RowHighlighted() {
    if (!g_state) return false;
    uintptr_t menu = mem::ReadOr<uintptr_t>(g_state + kStateMenu, 0);
    if (!MenuIsOurs(menu)) return false;
    int cur = mem::ReadOr<int>(g_state + kStateCursor, -1);
    if (cur < 0 || cur >= kItemCount) return false;
    uintptr_t items = mem::ReadOr<uintptr_t>(menu + 8, 0);
    return NameIsOurs(mem::ReadOr<uintptr_t>(items + cur * 8, 0));
}
// The menu state lives close to the pause menu's own data, so only the neighbourhood of our item's name is searched:
// first the item (name pointer followed by our hash), from it the menu, then the place that points at that menu and
// has -1 in the next int (the state's "current menu" field).
static bool LocateState(uintptr_t key, uintptr_t span) {
    uintptr_t lo = key > span ? key - span : 0x10000, hi = key + span;
    uintptr_t menu = 0;
    ForEachHeapChunk(lo, hi, [&](uintptr_t base, const uint8_t* b, size_t n) {
        for (size_t i = (8 - (base & 7)) & 7; i + 16 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, b + i, 8);
            if (v != key) continue;
            uint64_t h;
            memcpy(&h, b + i + 8, 8);
            if (h != kItemHash) continue;
            uintptr_t m = mem::ReadOr<uintptr_t>(base + i + 0x28, 0);
            if (MenuIsOurs(m)) { menu = m; return false; }
        }
        return true;
    });
    if (!menu) return false;
    uintptr_t state = 0;
    ForEachHeapChunk(lo, hi, [&](uintptr_t base, const uint8_t* b, size_t n) {
        for (size_t i = (8 - (base & 7)) & 7; i + 16 <= n; i += 8) {
            uint64_t v;
            memcpy(&v, b + i, 8);
            if (v != menu) continue;
            int32_t next;
            memcpy(&next, b + i + 8, 4);
            if (next != -1) continue;
            uintptr_t cand = base + i - kStateMenu;
            int cur = mem::ReadOr<int>(cand + kStateCursor, -1);
            if (cur < 0 || cur >= kItemCount) continue;
            state = cand;
            return false;
        }
        return true;
    });
    if (!state) return false;
    g_state = state;
    Log("pausemenu: menu state at %llX (menu %llX)", (unsigned long long)state, (unsigned long long)menu);
    return true;
}

// Tick (render thread) and Shutdown (unload thread) exclude each other, and nothing is started once Shutdown has run:
// a Tick still in flight when the mod unloads must not patch again or start a search thread behind Shutdown's back.
static std::mutex g_tickMtx;
static bool g_down = false;   // guarded by g_tickMtx

void Tick(bool offlinePractice, bool paused) {
    std::lock_guard<std::mutex> tl(g_tickMtx);
    if (g_down) return;
    const ULONGLONG now = GetTickCount64();
    Block b = g_block.load();
    if (offlinePractice) {
        if (b == Block::Unknown && now >= g_nextSearch && g_searches < 20) {
            if (g_thread.joinable()) g_thread.join();
            g_block = Block::Searching;
            g_nextSearch = now + 5000;
            ++g_searches;
            g_thread = std::thread(SearchThread);
        } else if (b == Block::Original && !paused) {
            Apply();
        }
        // Locate the menu state once the patched menu has been shown (the text lookup has then seen our item). The
        // search runs once per name pointer; a state that is already known and still shows our menu is kept.
        uintptr_t key = g_keyPtr;
        if (g_block == Block::Patched && paused && key && key != g_stateKey && now >= g_nextLocate) {
            if (g_state && MenuIsOurs(mem::ReadOr<uintptr_t>(g_state + kStateMenu, 0))) {
                g_stateKey = key;
            } else {
                static int fails = 0;
                g_state = 0;
                if (LocateState(key, 32u << 20) || (fails == 2 && LocateState(key, 512u << 20))) { g_stateKey = key; fails = 0; }
                else if (++fails >= 3) { g_stateKey = key; fails = 0; Log("pausemenu: menu state not found near %llX", (unsigned long long)key); }
                g_nextLocate = now + 400;
            }
        }
    } else if (b == Block::Patched) {
        Restore();
    }
}

void Shutdown() {
    g_stop = true;
    std::lock_guard<std::mutex> tl(g_tickMtx);
    g_down = true;
    if (g_thread.joinable()) g_thread.join();
    if (g_block == Block::Patched) Restore();
    g_state = 0;
}

}
