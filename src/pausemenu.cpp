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
static const int kItemCount = pmpatch::kItemCount;   // practice menu items once patched
static const int kItemPos = pmpatch::kItemPos;       // our row
// menu item: +0x00 name (char*), +0x08 callback hash, +0x28 the menu it belongs to
// menu:      +0x08 items (item**), +0x10 count
// menu state (data of MenuScreen.mko): +0x58 current menu, +0x60 always -1, +0x6C cursor index
static const int kStateMenu = 0x58, kStateCursor = 0x6C;
// what never changes in that data: +0x128 holds this list. The game keeps the live copy anywhere in its memory (seen next
// to the pause menu's own data, and 6 GB away from it), so it is looked for by content.
static const int kStateMark = 0x128;
static const uint64_t kMark[5] = {0x4B0, 0x0000000700000006ull, 0x0000000100000000ull, 0x0000000300000002ull, 0x0000000500000004ull};

enum class Block { Unknown, Searching, Original, Patched, Unsupported };
static std::atomic<Block> g_block{Block::Unknown};
static std::atomic<uintptr_t> g_blob{0};
static std::atomic<uintptr_t> g_keyPtr{0};        // where the game keeps our item's name (seen by the text lookup)
static std::atomic<bool> g_stop{false};
static std::atomic<uintptr_t> g_state{0};        // menu state base, 0 = not located
static ULONGLONG g_nextSearch = 0, g_nextScan = 0;
static int g_searches = 0;
static std::thread g_thread;
static std::thread g_scanThread;                  // looks for copies of the menu state
static std::atomic<bool> g_scanning{false};
static std::mutex g_candMtx;
static std::vector<uintptr_t> g_cands;            // guarded by g_candMtx
static std::mutex g_statusMtx;
static std::string g_status = "off";

static std::atomic<bool> g_signal{false}, g_started{false};
void UseSignal() { g_signal = true; }
bool HasSignal() { return g_signal; }
void RowStarted() { g_started = true; }
bool TakeStarted() { return g_started.exchange(false); }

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
static bool StateShowsOurs(uintptr_t st) {
    return st && mem::ReadOr<int>(st + kStateMenu + 8, 0) == -1 && MenuIsOurs(mem::ReadOr<uintptr_t>(st + kStateMenu, 0));
}
// Worker thread. want = the pause menu is open: find the copy whose current menu is ours (the known copies first, they
// take a few milliseconds; then all of memory). Otherwise only collect the copies, ready for the first pause.
static void ScanThread(bool want) {
    const ULONGLONG t0 = GetTickCount64();
    uintptr_t live = 0;
    std::vector<uintptr_t> known;
    { std::lock_guard<std::mutex> l(g_candMtx); known = g_cands; }
    if (want) for (uintptr_t c : known) if (g_stop || StateShowsOurs(c)) { live = c; break; }
    if (!live && !g_stop) {
        std::vector<uintptr_t> found;
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        ForEachHeapChunk((uintptr_t)si.lpMinimumApplicationAddress, (uintptr_t)si.lpMaximumApplicationAddress, [&](uintptr_t base, const uint8_t* b, size_t n) {
            for (size_t i = (8 - (base & 7)) & 7; i + sizeof(kMark) <= n && i < (1 << 20); i += 8) {
                uint64_t v;
                memcpy(&v, b + i, 8);
                if (v != kMark[0] || memcmp(b + i, kMark, sizeof(kMark)) != 0) continue;
                const uintptr_t st = base + i - kStateMark;
                found.push_back(st);
                if (want && StateShowsOurs(st)) { live = st; return false; }
            }
            return found.size() < 200000;
        });
        if (!live) { std::lock_guard<std::mutex> l(g_candMtx); g_cands.swap(found); }
        Log("pausemenu: %d copies of the menu state read in %llu ms", (int)(live ? known.size() : g_cands.size()), (unsigned long long)(GetTickCount64() - t0));
    }
    if (live) { g_state = live; Log("pausemenu: menu state at %llX (after %llu ms)", (unsigned long long)live, (unsigned long long)(GetTickCount64() - t0)); }
    g_scanning = false;
}
static void StartScan(bool want) {
    if (g_scanning.exchange(true)) return;
    if (g_scanThread.joinable()) g_scanThread.join();
    g_scanThread = std::thread(ScanThread, want);
}

// Tick (render thread) and Shutdown (unload thread) exclude each other, and nothing is started once Shutdown has run:
// a Tick still in flight when the mod unloads must not patch again or start a search thread behind Shutdown's back.
static std::mutex g_tickMtx;
static bool g_down = false;   // guarded by g_tickMtx

void Tick(bool offlinePractice, bool paused, bool rootMenu) {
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
        // the menu state: looked for once at the start of a session, and again when the menu is open and none of the
        // copies found so far is the live one (g_state itself is kept: it stays valid from one pause to the next)
        const Block cur = g_block;
        if (!g_signal && (cur == Block::Patched || cur == Block::Original)) {
            static bool first = true;
            if (first) { first = false; StartScan(false); }
            else if (paused && rootMenu && cur == Block::Patched && g_keyPtr) {
                if (StateShowsOurs(g_state)) g_nextScan = now + 2000;
                else if (!g_scanning && now >= g_nextScan) { g_nextScan = now + 5000; StartScan(true); }   // also while a submenu is open: harmless, nothing matches
            } else g_nextScan = 0;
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
    if (g_scanThread.joinable()) g_scanThread.join();
    if (g_block == Block::Patched) Restore();
    g_state = 0;
}

}
