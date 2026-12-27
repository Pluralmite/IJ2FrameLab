#include "movelist.h"
#include "log.h"
#include <windows.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <cstring>
#include <cctype>
#include <algorithm>

namespace movelist {

static std::mutex g_mtx;
static std::map<std::string, Entry> g_table;
static std::atomic<bool> g_scanning{false};
static std::atomic<int> g_gen{0};
static std::atomic<bool> g_again{false};   // asked for while one was running: that one may have passed the new data already

static bool ReadName(uintptr_t p, std::string& out) {
    char b[72];
    SIZE_T got = 0;
    if (p < 0x10000 || !ReadProcessMemory(GetCurrentProcess(), (void*)p, b, sizeof(b), &got) || got != sizeof(b)) return false;
    int n = 0;
    while (n < 70 && b[n] > 32 && b[n] < 127) ++n;
    if (n < 3 || b[n] != 0) return false;
    out.assign(b, n);
    return true;
}

static void ScanOnce() {
    ULONGLONG t0 = GetTickCount64();
    std::map<std::string, Entry> found;
    MEMORY_BASIC_INFORMATION mbi;
    uintptr_t a = 0x10000;
    std::vector<uint8_t> buf;
    size_t scanned = 0;
    while (a < 0x7FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof(mbi))) {
        uintptr_t next = (uintptr_t)mbi.BaseAddress + mbi.RegionSize;
        bool ok = mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && (mbi.Protect & PAGE_READWRITE) && !(mbi.Protect & PAGE_GUARD) &&
                  mbi.RegionSize < (256u << 20);
        if (ok) {
            buf.resize(mbi.RegionSize);
            SIZE_T got = 0;
            if (ReadProcessMemory(GetCurrentProcess(), mbi.BaseAddress, buf.data(), mbi.RegionSize, &got) && got >= 0x100) {
                scanned += got;
                const int32_t* I = (const int32_t*)buf.data();
                size_t n = got / 4;
                for (size_t i = 0; i + 26 <= n; i += 2) {   // starts with a pointer: 8-aligned
                    if (I[i + 2] != 1 || I[i + 4] || I[i + 5] || I[i + 6]) continue;   // (quick no, for almost all of the memory)
                    Entry e;
                    if (!ParseRecord(I + i, e)) continue;
                    uintptr_t np;
                    memcpy(&np, I + i, 8);
                    if (ReadName(np, e.name)) Merge(found, e);
                }
            }
        }
        a = next;
    }
    {
        std::lock_guard<std::mutex> l(g_mtx);
        g_table.swap(found);
    }
    {
        // also write it out (used by the automatic sweep)
        char path[MAX_PATH];
        HMODULE self = nullptr;
        GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&ScanOnce, &self);
        GetModuleFileNameA(self, path, MAX_PATH);
        std::string dir = path;
        dir = dir.substr(0, dir.find_last_of("\\/") + 1);
        FILE* f = fopen((dir + "IJ2FrameLab_movelist.txt").c_str(), "w");
        if (f) {
            std::lock_guard<std::mutex> l(g_mtx);
            for (auto& kv : g_table) {
                const Entry& e = kv.second;
                fprintf(f, "%s %d %.4f %.4f %d %d %d %d %d %d %d %03X\n", e.name.c_str(), e.type, e.damage, e.blockDamage, e.startup, e.active, e.recovery,
                        e.blockAdv, e.hitAdv, e.cancel, e.category, e.flags);
            }
            fclose(f);
        }
    }
    Log("movelist: %d entries found in %.1f s (%zu MB scanned)", (int)g_table.size(), (GetTickCount64() - t0) / 1000.0, scanned >> 20);
    g_gen++;
}
static void ScanThread() {
    do {
        do { g_again = false; ScanOnce(); } while (g_again);
        g_scanning = false;
    } while (g_again && !g_scanning.exchange(true));
}

void RequestScan() {
    g_again = true;
    bool expected = false;
    if (!g_scanning.compare_exchange_strong(expected, true)) return;
    std::thread(ScanThread).detach();
}
bool Scanning() { return g_scanning; }
int Generation() { return g_gen; }
std::map<std::string, Entry> Table() { std::lock_guard<std::mutex> l(g_mtx); return g_table; }

} // namespace movelist
