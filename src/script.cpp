// IJ2FrameLab - see script.h
#include "script.h"
#include "log.h"
#include "memory.h"
#include <cstring>
#include <unordered_map>
#include <windows.h>

namespace script {

// the running script: +1448 result, +1488 the function it is in, +14A0 -> arguments (room for 12, 8 bytes each)
static const int kResult = 0x1448, kFunction = 0x1488, kArgs = 0x14A0, kRoom = 12;
static std::unordered_map<uint32_t, uintptr_t> g_native;
static uintptr_t* g_ctx = nullptr;               // -> the running script's state
static uintptr_t* g_active = nullptr;            // -> the script file it belongs to
typedef uintptr_t (*FindFn)(uintptr_t file, uint32_t hash, uintptr_t* owner);
typedef void (*EnterFn)(uintptr_t owner, uintptr_t function);
static FindFn f_Find = nullptr;
static EnterFn f_Enter = nullptr;

static uintptr_t Rel(uintptr_t at, int disp) { int32_t r; return mem::ReadRaw(at + disp, &r, 4) ? at + disp + 4 + r : 0; }

bool Init() {
    const uintptr_t lo = mem::ModuleBase(), hi = lo + mem::ModuleSize();
    for (uintptr_t p = lo; p < hi;) {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery((void*)p, &mi, sizeof(mi))) break;
        const uintptr_t a = (uintptr_t)mi.BaseAddress, b = a + mi.RegionSize < hi ? a + mi.RegionSize : hi;
        const DWORD pr = mi.Protect & 0xFF;
        if (mi.State == MEM_COMMIT && !(mi.Protect & PAGE_GUARD) && (pr == PAGE_READWRITE || pr == PAGE_WRITECOPY || pr == PAGE_READONLY))
            for (uintptr_t q = (a + 7) & ~(uintptr_t)7; q + 16 <= b; q += 8) {   // table of {hash, 1, address}
                const uint32_t* w = (const uint32_t*)q;
                if (w[1] != 1 || w[0] < 0x10000) continue;
                const uintptr_t f = *(const uintptr_t*)(q + 8);
                if (f > lo && f < hi) g_native.emplace(w[0], f);
            }
        p = a + mi.RegionSize;
    }
    // "run this function" (hash 3F005BD7): sub rsp / mov rax,[ctx] / lea / mov rcx,[rax+14A0] / mov rax,[active] / ... / call find / ... / jmp enter
    const uintptr_t w = Native(0x3F005BD7);
    static const uint8_t code[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05};
    uint8_t is[0x43] = {};
    if (!w || !mem::ReadRaw(w, is, sizeof(is)) || memcmp(is, code, sizeof(code)) || is[0x17] != 0x48 || is[0x18] != 0x8B || is[0x19] != 0x05 || is[0x28] != 0xE8 || is[0x3E] != 0xE9) {
        Log("script: the call by name was not found (%d natives) - another game version?", (int)g_native.size());
        return false;
    }
    g_ctx = (uintptr_t*)Rel(w, 7); g_active = (uintptr_t*)Rel(w, 0x1A);
    f_Find = (FindFn)Rel(w, 0x29); f_Enter = (EnterFn)Rel(w, 0x3F);
    Log("script: %d natives, running script at rva %llX", (int)g_native.size(), (unsigned long long)((uintptr_t)g_ctx - lo));
    return true;
}
bool Ready() { return g_ctx && g_active && f_Find && f_Enter; }
uintptr_t Native(uint32_t hash) { const auto i = g_native.find(hash); return i == g_native.end() ? 0 : i->second; }

static uint64_t* Args() { return *(uint64_t**)(*g_ctx + kArgs); }
uint64_t Arg(int i) { return Args()[i]; }
void SetArg(int i, uint64_t v) { Args()[i] = v; }

uint64_t Result() { return *(uint64_t*)(*g_ctx + kResult); }
void SetResult(uint64_t v) { *(uint64_t*)(*g_ctx + kResult) = v; }

uint64_t Call(uint32_t hash, std::initializer_list<uint64_t> args) {
    const uintptr_t f = Native(hash);
    if (!f) { Log("script: native %08X is missing", hash); return 0; }
    uint64_t was[kRoom];
    uint64_t* const result = (uint64_t*)(*g_ctx + kResult);
    const uint64_t r0 = *result;
    memcpy(was, Args(), sizeof(was));
    memset(Args(), 0, sizeof(was));
    int n = 0;
    for (uint64_t a : args) if (n < kRoom) Args()[n++] = a;
    *result = 0;
    ((void (*)())f)();
    const uint64_t r = *(uint64_t*)(*g_ctx + kResult);
    memcpy(Args(), was, sizeof(was));
    *(uint64_t*)(*g_ctx + kResult) = r0;
    return r;
}
bool Running(uint32_t hash) {
    if (!g_ctx || !*g_ctx || !*g_active) return false;
    uintptr_t owner = *g_active;
    const uintptr_t f = f_Find(*g_active, hash, &owner);
    return f && *(uintptr_t*)(*g_ctx + kFunction) == f;
}
bool Run(uint32_t hash, std::initializer_list<uint64_t> args, uint32_t via) {
    uintptr_t file = *g_active;
    if (via && !f_Find(*g_active, via, &file)) { Log("script: function %08X is not loaded", via); return false; }
    uintptr_t owner = file;
    const uintptr_t f = f_Find(file, hash, &owner);
    if (!f) { Log("script: function %08X is not loaded", hash); return false; }
    int n = 0;
    for (uint64_t a : args) SetArg(n++, a);
    f_Enter(owner, f);
    return true;
}

}
