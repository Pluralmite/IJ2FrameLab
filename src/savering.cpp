// IJ2FrameLab - see savering.h
#include "savering.h"
#include "log.h"
#include "memory.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>
#include "MinHook.h"

namespace ring {
// in the saver (rva 48DF8B0): +68 the list: where its memory begins and ends, the newest, the end of the oldest, how many. New ones go in front.
// A save, E8 bytes: +0 frame, +8 its data {pointer, count, room}, one part of 18 bytes for each object {object, bytes, count, room}; +18 / +68 what
// was destroyed / made since the save before. Inline lists have a null pointer, so a save can be moved as it is.
struct List { uint8_t *begin, *end, *newest, *oldestEnd; int count; };
struct Part { uintptr_t object; void* bytes; int count, room; };
struct Parts { Part* p; int count, room; };
static const int kSize = 0xE8, kList = 0x68, kData = 8;
static void (*f_Drop)(uint8_t* save) = nullptr;                // 21F18A0: what was destroyed goes for good, all memory is given back
static void (*f_FreeParts)(Parts* data) = nullptr;             // 22195A0
static void (*f_Free)(void* p) = nullptr;                      // 176A540
static uint8_t* g_ours = nullptr;                              // kRoom saves, never given back: reused for the next replay
static uint8_t *g_begin = nullptr, *g_end = nullptr;           // the game's own

static List* Of(const uint8_t* s) { return (List*)(s + kList); }
static uint8_t* At(const List* l, int i) { uint8_t* p = l->newest + (size_t)i * kSize; return p >= l->end ? p - (l->end - l->begin) : p; }

bool Init(uintptr_t save) {
    auto call = [&](int at) -> uintptr_t { uint8_t b = 0; int32_t r = 0; return mem::Read(save + at, b) && b == 0xE8 && mem::Read(save + at + 1, r) ? save + at + 5 + r : 0; };
    const uintptr_t parts = call(0x1A3), free = call(0x1AD), push = call(0x306), drop = call(0x311);
    static const uint8_t front[8] = {0x48, 0x81, 0x43, 0x10, 0x18, 0xFF, 0xFF, 0xFF};   // the newest goes down by E8
    static const uint8_t list[4] = {0x48, 0x8D, 0x4F, kList};                          // the list it goes into
    uint8_t a[8] = {}, b[4] = {};
    if (!parts || !free || !push || !drop || !mem::ReadRaw(push + 0x59, a, 8) || memcmp(a, front, 8) || !mem::ReadRaw(save + 0x2FD, b, 4) || memcmp(b, list, 4)) return false;
    f_FreeParts = (void (*)(Parts*))parts; f_Free = (void (*)(void*))free; f_Drop = (void (*)(uint8_t*))drop;
    return true;
}
bool Grown() { return g_begin != nullptr; }
int Count(const uint8_t* s) { return Of(s)->count; }
int Room(const uint8_t* s) { return (int)((Of(s)->end - Of(s)->begin) / kSize); }

static void MoveTo(List* l, uint8_t* begin, uint8_t* end) {     // all of them fit
    const int n = l->count;
    for (int i = 0; i < n; ++i) { uint8_t* const from = At(l, i); memcpy(begin + (size_t)i * kSize, from, kSize); memset(from, 0, kSize); }
    l->begin = begin; l->end = end; l->newest = begin;
    l->oldestEnd = begin + (size_t)n * kSize == end ? begin : begin + (size_t)n * kSize;
}
static places::Book g_book;
static uintptr_t g_saver = 0;                                  // where the game keeps the pointer to the saver
static bool g_lending = false;                                 // only while the list is ours
static void (*o_Retire)(uint8_t*) = nullptr;                   // 120CB50: an object is thrown away; a save still knows it
static void (*o_Revive)(uint8_t*) = nullptr;                   // 120CB30: it is back after a restore
static void (*o_Final)(uint8_t*, int) = nullptr;               // 11F7A10: no save knows it any more
static void (*o_Make)(uint8_t*) = nullptr;                     // 1200840: a new object gets its place
static int (*f_Elsewhere)(void*) = nullptr;                    // 11C9530: is this not the fight's own work? such objects are not in a save
static uintptr_t g_elsewhere = 0;

// The memory of these objects is a block of its own, 6 MB, full after two minutes of saves. While the list is ours, new ones go into a larger block,
// made by the game's own function; what is given back finds its block by address, so an object may outlive the change.
static uint8_t** g_block = nullptr;                            // 43DEA00: where the game has the pointer to the block
static uint8_t *g_usual = nullptr, *g_large = nullptr;
static uint8_t* (*f_NewBlock)(size_t bytes) = nullptr;         // 1161780
static const size_t kBlock = 64u << 20;                        // 1 KB for each frame: 18 minutes
static const char* const kBlockName = "IJ2FL_BLOCK";           // in the environment of the game: one block, however often the mod is loaded again

static bool FindBlock() {
    const uintptr_t make = mem::FindPattern("48 83 EC 28 48 83 3D ? ? ? ? 00 75 11 B9 00 00 20 01 E8"), use = mem::FindPattern("65 4C 8B 04 25 58 00 00 00 4C 8B C9 8B 05 ? ? ? ? 83 FA 02");
    uint8_t b[3] = {};
    int32_t r = 0, q = 0;
    if (!make || !use || !mem::ReadRaw(use + 0x27, b, 3) || b[0] != 0x48 || b[1] != 0x8B || b[2] != 0x0D || !mem::Read(use + 0x2A, r) || !mem::Read(make + 0x14, q)) return false;
    g_block = (uint8_t**)(use + 0x2E + r); f_NewBlock = (uint8_t* (*)(size_t))(make + 0x18 + q);
    char t[32] = {};
    if (GetEnvironmentVariableA(kBlockName, t, sizeof(t))) g_large = (uint8_t*)strtoull(t, nullptr, 16);
    return true;
}
static void LargeBlock(bool on) {
    if (!g_block || !*g_block) return;
    if (on && *g_block != g_large) {
        if (!g_large) {
            g_large = f_NewBlock(kBlock);
            char t[32];
            snprintf(t, sizeof(t), "%llX", (unsigned long long)g_large);
            if (g_large) SetEnvironmentVariableA(kBlockName, t);
            Log("saves: a block of %d MB for the fight's objects: %s", (int)(kBlock >> 20), g_large ? "made" : "failed");
        }
        if (g_large) { g_usual = *g_block; *g_block = g_large; }
    } else if (!on && g_usual) { *g_block = g_usual; g_usual = nullptr; }
}

static void h_Retire(uint8_t* o) { if (g_lending) g_book.Retired(o); o_Retire(o); }
static void h_Revive(uint8_t* o) { g_book.Revived(o); o_Revive(o); }
static void h_Final(uint8_t* o, int how) { g_book.Final(o); o_Final(o, how); }
static void h_Make(uint8_t* o) {
    if (g_book.Lent() || g_book.Waiting()) {
        const uint8_t* const s = *(const uint8_t* const*)g_saver;
        g_book.Making(o, s && (o[0xC] & 1) && s[0x20] && !s[0x22] && !f_Elsewhere(*(void**)g_elsewhere));
    }
    o_Make(o);
}
bool HookPlaces(uintptr_t saverAt) {
    const uintptr_t make = mem::FindPattern("48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 44 8B 05 ? ? ? ? 48 8B D9 41 81 F8 70 17 00 00");
    const uintptr_t retire = mem::FindPattern("8B 41 08 48 8D 15 ? ? ? ? 81 0C 82 00 00 00 40 BA 01 00 00 00 48 8B 01"), revive = mem::FindPattern("8B 41 08 83 61 0C FB 48 8D 0D ? ? ? ? 81 24 81 FF FF FF BF C3");
    const uintptr_t final = mem::FindPattern("40 53 48 83 EC 20 8B 41 08 48 8B D9 48 8D 0D ? ? ? ? 81 0C 81 00 00 00 40 48 8B CB 48 8B 03 85 D2");
    if (!make || !retire || !revive || !final) return false;
    auto rel = [](uintptr_t at, int op, int disp, int len) -> uintptr_t { uint8_t b[2] = {}; int32_t r = 0; return mem::ReadRaw(at, b, 2) && (b[0] == op || b[1] == op) && mem::Read(at + disp, r) ? at + len + r : 0; };
    const uintptr_t head = rel(make + 0xF, 0x8B, 3, 7), table = rel(make + 0x2B, 0x8D, 3, 7), serial = rel(make + 0x4F, 0x05, 2, 6), count = rel(make + 0x6C, 0x01, 3, 7);
    const uintptr_t known = rel(make + 0x8E, 0xE8, 1, 5);      // 2296B30: is it one the saves know of
    if (!head || !table || !serial || !count || !known || head != table + places::kPlaces * 4 || rel(retire + 3, 0x8D, 3, 7) != table || rel(revive + 7, 0x8D, 3, 7) != table || rel(final + 0xC, 0x8D, 3, 7) != table) return false;
    const uintptr_t who = rel(known + 0x15, 0x8B, 3, 7), elsewhere = rel(known + 0x1C, 0xE8, 1, 5);
    if (!who || !elsewhere) return false;
    if (!FindBlock()) return false;
    g_saver = saverAt; g_elsewhere = who; f_Elsewhere = (int (*)(void*))elsewhere;
    const struct { uintptr_t at; void* to; void** orig; } h[] = {{retire, (void*)h_Retire, (void**)&o_Retire}, {revive, (void*)h_Revive, (void**)&o_Revive}, {final, (void*)h_Final, (void**)&o_Final}, {make, (void*)h_Make, (void**)&o_Make}};
    for (auto& x : h) if (MH_CreateHook((void*)x.at, x.to, x.orig) != MH_OK) return false;
    g_book.Init((uint32_t*)table, (uint32_t*)head, (uint32_t*)count, (uint32_t*)serial);
    for (auto& x : h) MH_EnableHook((void*)x.at);
    return true;
}
void Saved() { if (g_book.Ready()) g_book.Saved(g_lending); }
const places::Book& Book() { return g_book; }
int FreePlaces() { return g_book.Ready() ? (int)(g_book.Free() + g_book.Spare()) : 0; }

bool Grow(uint8_t* s) {
    if (!f_Drop) return false;
    if (Grown()) return true;
    List* const l = Of(s);
    if (!l->begin || Room(s) < 2 || Room(s) > 64 || l->count < 0 || l->count > Room(s)) { Log("saves: the game's list is not as expected (%d of %d)", l->count, Room(s)); return false; }
    if (!g_ours) g_ours = (uint8_t*)VirtualAlloc(nullptr, (size_t)kRoom * kSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!g_ours) return false;
    g_begin = l->begin; g_end = l->end;
    MoveTo(l, g_ours, g_ours + (size_t)kRoom * kSize);
    g_lending = g_book.Ready();
    LargeBlock(true);
    return true;
}
void Drop(uint8_t* s, int keep) {
    List* const l = Of(s);
    while (l->count > keep) {
        uint8_t* const p = At(l, l->count - 1);
        f_Drop(p); memset(p, 0, kSize);
        l->oldestEnd = p;
        --l->count;
    }
}
void Shrink(uint8_t* s) {
    if (!Grown()) return;
    List* const l = Of(s);
    if (l->begin == g_ours) { Drop(s, (int)((g_end - g_begin) / kSize)); MoveTo(l, g_begin, g_end); }
    g_begin = g_end = nullptr;
    g_lending = false;
    g_book.Forget();
    LargeBlock(false);
}
void Close() { g_lending = false; if (g_book.Ready()) g_book.Close(); }
void FreeData(uint8_t* s, int i) {
    if (i < 0 || i >= Count(s)) return;
    Parts* const d = (Parts*)(At(Of(s), i) + kData);
    if (!d->p) return;
    f_FreeParts(d); f_Free(d->p);
    d->p = nullptr; d->count = d->room = 0;
}

}
