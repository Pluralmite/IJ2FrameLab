// IJ2FrameLab - see replay.h
#include "replay.h"
#include "config.h"
#include "gameinput.h"
#include "ij2.h"
#include "log.h"
#include "memory.h"
#include "menuitem.h"
#include "pausemenu.h"
#include "pickmodel.h"
#include "savering.h"
#include "script.h"
#include "scrubmodel.h"
#include "spoken.h"
#include "MinHook.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <sstream>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <windows.h>

namespace rp {
using takem::Ask;
using takem::Do;
using takem::State;

// ---- the game (rvas of the Steam build of Dec 2026, only for the log and RE notes; everything is found by its bytes)
// MatchInputPlayback: +8 paused, +D8..+110 where the replay is (offset of its clock, next presses of both players, ended), +30 / +38 the two
// files of presses (+68 position). Its sync(id, data) is called for everything a match has to agree on; FF0010 / FF0011 are the presses of P1 / P2.
typedef void (*SyncFn)(uint8_t* self, uint32_t id, uint32_t* data, int size, int x);
typedef void (*CheckFn)(uint8_t* self, uint32_t id, void* data, int size);
typedef void (*SaveFn)(uint8_t* saver, uint8_t force);
typedef void (*PictureFn)(uint8_t* rollback);
typedef uint8_t (*ConfirmFn)(uint8_t* saver);
typedef void (*RestoreFn)(uint8_t* rollback, int back);
typedef void (*ForgetFn)(uint8_t* saver);
typedef void (*StartSavingFn)();
typedef void (*InfoFn)(void* x, int shown);
typedef void (*InfoTextFn)(void* screen, const wchar_t* text);
typedef void (*InfoKeyFn)(uint8_t* self, uint8_t* pad);
typedef void (*NativeFn)();
static SyncFn o_Sync = nullptr;            // 3D8B80
static CheckFn o_Check = nullptr;          // 3D92F0: "is the match still what was recorded?"
static SaveFn o_Save = nullptr;            // 22CC590
static PictureFn o_Picture = nullptr;      // 16E2160: once per picture, before the ticks of the match
static ConfirmFn o_Confirm = nullptr;      // 22BA1F0: a frame that can no longer be taken back
static RestoreFn f_Restore = nullptr;      // 1701DA0
static ForgetFn f_Forget = nullptr;        // 224F9A0
static StartSavingFn f_StartSaving = nullptr;   // 1208730
static InfoFn o_Info = nullptr;            // 3FF570: "(X) HIDE INFO" at the bottom of a replay
static InfoTextFn o_InfoText = nullptr;    // F88290
static InfoKeyFn o_InfoKey = nullptr;      // 3B81C0: X
static NativeFn o_BuildMenu = nullptr;     // script native acf880e7
static int (*o_StageChange)(uint8_t*, uint8_t*, uint8_t*, uint8_t*, void*, void*, void*, void*) = nullptr;   // 930CD0: starts one, if this hit can
static uintptr_t g_curAt = 0, g_saverAt = 0, g_extraAt = 0;   // extra: ticks to run on top in this picture (tests only)

static const uint32_t kP1 = 0xFF0010, kP2 = 0xFF0011, kRandom = 0xFF0006, kBuildMenu = 0xACF880E7;
static const int kFrom = 0xD8, kTo = 0x110, kEnded = 0x10C, kFile = 0x30, kPos = 0x68;
static const int kSaving = 0x20, kBusy = 0x21;                 // in the saver
static const int kFrame = 0xA0, kFlags = 8, kClock = 0xFFC, kFighterState = 0xA34, kCutscene = 0x10000, kInMove = 0xD000, kMatchOver = 2, kRoundOver = 8;   // in the game info

static std::atomic<bool> g_ready{false}, g_down{false};
static std::atomic<int> g_ask{0};
static std::atomic<bool> g_taken{false};
static std::mutex g_mtx;
static View g_view;                                             // guarded by g_mtx

// ---- game thread
static takem::Model g_model;
static takem::Hands g_hands;
static uint8_t* g_play = nullptr;                               // the replay that was taken over
static uint32_t g_moment = 0;                                   // the frame of it
static uint32_t g_before = 0, g_lastFrame = 0;
static bool g_still = false, g_inInfo = false, g_shown = true;
static int g_textFor = -1, g_labels = -1;
static bool g_watchEnd = false;
static bool g_haveStep = false;                                 // a random number after that was the recorded one
static uint8_t* g_after = nullptr;                              // the replay goes on after a takeover
static std::atomic<uint32_t> g_skipTo{0};
static uint32_t g_takeAt = 0; static int g_takeWho = 1;          // test builds

static bool Named(uintptr_t vt, const char* type) {             // the class a vtable belongs to, as its compiler wrote it down
    const uintptr_t col = vt ? mem::ReadOr<uintptr_t>(vt - 8, 0) : 0;
    const uint32_t at = col ? mem::ReadOr<uint32_t>(col + 12, 0) : 0;
    char name[64] = {};
    const size_t n = strlen(type) + 1;
    return at && n <= sizeof(name) && mem::ReadRaw(mem::ModuleBase() + at + 0x10, name, n) && !memcmp(name, type, n);
}
static bool IsPlayback(uintptr_t p) {
    static std::atomic<uintptr_t> known{0};
    const uintptr_t vt = p ? mem::ReadOr<uintptr_t>(p, 0) : 0;
    if (!vt) return false;
    if (vt != known && !Named(vt, ".?AUMatchInputPlayback@@")) return false;
    known = vt;
    return true;
}
static uint8_t* Current() { const uintptr_t p = g_curAt ? mem::ReadOr<uintptr_t>(g_curAt, 0) : 0; return IsPlayback(p) ? (uint8_t*)p : nullptr; }
bool Available() { return g_ready; }
bool Playing() { return g_ready && Current(); }
bool Taken() { return g_taken; }
static uint32_t Frame() { const uintptr_t g = ij2::GameInfo(); return g ? mem::ReadOr<uint32_t>(g + kFrame, 0) : 0; }
bool MatchDecided() { const uintptr_t g = ij2::GameInfo(); return g && (mem::ReadOr<uint32_t>(g + kFlags, 0) & kMatchOver); }
static uint32_t Held() { uint32_t w[gin::kDevices], all = 0; gin::Words(w); for (uint32_t x : w) all |= x; return all; }

// Where the replay is in its files.
static const int kChecks = 0x20, kPlace = 0x60, kPlaceSize = 0x20;   // kChecks: in the playback, the file of what is compared; +60 there where it is
static const int kFiles[] = {0x10, 0x18, 0x28, 0x30, 0x38, 0xA0};    // events (one for each new health bar), .., the presses of P1 and P2; +68 there where it is
struct Reading { uint8_t state[kTo - kFrom], checks[kPlaceSize]; uint32_t pos[sizeof(kFiles) / sizeof(kFiles[0])]; };
static Reading KeepReading(uint8_t* p) {
    Reading r = {};
    memcpy(r.state, p + kFrom, sizeof(r.state));
    for (size_t i = 0; i < sizeof(kFiles) / sizeof(kFiles[0]); ++i) if (const uint8_t* const f = *(uint8_t**)(p + kFiles[i])) r.pos[i] = *(const uint32_t*)(f + kPos);
    if (const uint8_t* const f = *(uint8_t**)(p + kChecks)) memcpy(r.checks, f + kPlace, kPlaceSize);
    return r;
}
static void PutReading(uint8_t* p, const Reading& r) {
    memcpy(p + kFrom, r.state, sizeof(r.state));
    for (size_t i = 0; i < sizeof(kFiles) / sizeof(kFiles[0]); ++i) if (uint8_t* const f = *(uint8_t**)(p + kFiles[i])) *(uint32_t*)(f + kPos) = r.pos[i];
    if (uint8_t* const f = *(uint8_t**)(p + kChecks)) memcpy(f + kPlace, r.checks, kPlaceSize);
}
static uint8_t* Saver() { return g_saverAt ? (uint8_t*)mem::ReadOr<uintptr_t>(g_saverAt, 0) : nullptr; }

// The materials on a fighter's body: the game saves the state of those that were made for the fight and reads it back slot by slot, so a list of
// another make-up reads rubbish and crashes (a clash gives one fighter a tenth material, for some 300 frames). obj+20 actor, +2D0 its body,
// +300 who has the list, +280 / +288 / +28C the list, its length and its room.
static const int kActor = 0x20, kBody = 0x2D0, kOwner = 0x300, kMaterials = 0x280;
struct Look {
    uintptr_t owner[2] = {};
    std::vector<uintptr_t> list[2], kind[2];                    // kind: class and outermost package of each
    bool Same(const Look& o) const { return kind[0] == o.kind[0] && kind[1] == o.kind[1]; }
    bool Known() const { return !kind[0].empty() && !kind[1].empty(); }
};
static Look LookNow() {
    Look k;
    for (int i = 0; i < 2; ++i) {
        const uintptr_t o = ij2::GetObj(i), a = o ? mem::ReadOr<uintptr_t>(o + kActor, 0) : 0, b = a ? mem::ReadOr<uintptr_t>(a + kBody, 0) : 0;
        const uintptr_t w = k.owner[i] = b ? mem::ReadOr<uintptr_t>(b + kOwner, 0) : 0, at = w ? mem::ReadOr<uintptr_t>(w + kMaterials, 0) : 0;
        const int n = w ? mem::ReadOr<int>(w + kMaterials + 8, 0) : 0;
        for (int m = 0; m < n && m < 64; ++m) {
            const uintptr_t x = mem::ReadOr<uintptr_t>(at + 8 * m, 0);
            uintptr_t top = x ? mem::ReadOr<uintptr_t>(x + 0x60, 0) : 0;
            for (int d = 0; d < 16 && top; ++d) { const uintptr_t up = mem::ReadOr<uintptr_t>(top + 0x70, 0); if (!up) break; top = up; }
            k.list[i].push_back(x); k.kind[i].push_back(x ? mem::ReadOr<uintptr_t>(x, 0) : 0); k.kind[i].push_back(top);
        }
    }
    return k;
}
static Look g_look, g_usual;                                    // at the moment of a takeover; when the fight began
static void PutLookBack(const Look& to) {                                     // the last resort, when it does not come back by itself
    const Look now = LookNow();
    for (int i = 0; i < 2; ++i) {
        const uintptr_t w = now.owner[i];
        if (now.kind[i] == to.kind[i] || !w || w != to.owner[i]) continue;
        const uintptr_t at = mem::ReadOr<uintptr_t>(w + kMaterials, 0);
        const int n = (int)to.list[i].size(), room = mem::ReadOr<int>(w + kMaterials + 12, 0);
        Log("replay: P%d has %d materials, had %d%s", i + 1, (int)now.list[i].size(), n, at && n <= room ? "" : " - left as they are");
        if (!at || n > room) continue;
        for (int m = 0; m < n; ++m) mem::Write<uintptr_t>(at + 8 * m, to.list[i][m]);
        mem::Write<int>(w + kMaterials + 8, n);
    }
}

// What the game does not put back when it goes back further than its own few frames. Every object of the engine is in one list, 16 bytes each.
// - A super is a film with places for its figures, filled when it starts. The films stay loaded from match to match; after a jump out of one they
//   would still point at figures of this stage, and the game crashes when it unloads the stage. Object +A8 what is in the place.
// - Things of the stage that a fighter grabbed stay where he left them, and who grabs one steps to it: the replay went on a step beside itself.
//   Actor +F8 where it stands (three floats), +104 how it is turned (three ints); +1C0 its game object (which has the actor at +20), +48 there what
//   steers it, +40 there the matrix the game goes by.
static uintptr_t g_objectsAt = 0;
static void (*f_Moved)(uint8_t* actor, int onlyMoved) = nullptr;   // 20426F0: its parts follow
static const int kInPlace = 0xA8;
struct Stand {
    uint32_t at[6], matrix[16], drawn[60], last[6], count;
    struct Ref { uintptr_t p; uint32_t to[6]; } refs[3];
    bool operator!=(const Stand& o) const { return memcmp(this, &o, sizeof(o)) != 0; }
};
// What moves it: actor +208 a MotionController: +48 the motions on it (+50 how many), the last one counts; +68 the place it reached; a motion's own +28.
static constexpr int kMotion = 0x208, kMotions = 0x48, kReached = 0x68, kMotionAt = 0x28;
static constexpr int kShape = 0x130, kDrawn = 0x160;             // its shape, and there: its matrix, the way back, the space it takes, the matrix again. They follow late.
static uint32_t* MatrixOf(uintptr_t actor) {
    const uintptr_t o = mem::ReadOr<uintptr_t>(actor + 0x1C0, 0);
    const uintptr_t c = o && mem::ReadOr<uintptr_t>(o + 0x20, 0) == actor ? mem::ReadOr<uintptr_t>(o + 0x48, 0) : 0;
    return c ? (uint32_t*)(c + 0x40) : nullptr;
}
static Stand StandOf(uintptr_t actor) {
    Stand s = {};
    memcpy(s.at, (const void*)(actor + 0xF8), sizeof(s.at));
    if (const uint32_t* const m = MatrixOf(actor)) if (!mem::ReadRaw((uintptr_t)m, (char*)s.matrix, sizeof(s.matrix))) memset(s.matrix, 0, sizeof(s.matrix));
    if (const uintptr_t c = mem::ReadOr<uintptr_t>(actor + kShape, 0)) memcpy(s.drawn, (const void*)(c + kDrawn), sizeof(s.drawn));
    if (const uintptr_t c = mem::ReadOr<uintptr_t>(actor + kMotion, 0)) {
        const uintptr_t list = *(const uintptr_t*)(c + kMotions);
        memcpy(s.last, (const void*)(c + kReached), sizeof(s.last));
        s.count = *(const uint32_t*)(c + kMotions + 8);
        for (uint32_t i = 0; list && i < s.count && i < 3; ++i) { s.refs[i].p = ((const uintptr_t*)list)[i]; memcpy(s.refs[i].to, (const void*)(s.refs[i].p + kMotionAt), sizeof(s.refs[i].to)); }
    }
    return s;
}
static void PutStand(uintptr_t actor, const Stand& s) {
    memcpy((void*)(actor + 0xF8), s.at, sizeof(s.at));
    uint32_t* const m = MatrixOf(actor);
    static const uint32_t none[16] = {};
    if (m && memcmp(s.matrix, none, sizeof(none))) memcpy(m, s.matrix, sizeof(s.matrix));
    if (const uintptr_t c = mem::ReadOr<uintptr_t>(actor + kMotion, 0)) {
        const Stand now = StandOf(actor);
        memcpy((void*)(c + kReached), s.last, sizeof(s.last));
        for (uint32_t i = 0; i < s.count && i < now.count && i < 3; ++i) if (s.refs[i].p == now.refs[i].p) memcpy((void*)(s.refs[i].p + kMotionAt), s.refs[i].to, sizeof(s.refs[i].to));
    }
    f_Moved((uint8_t*)actor, 1);
    const uintptr_t c = mem::ReadOr<uintptr_t>(actor + kShape, 0);
    if (c && memcmp(s.drawn, none, sizeof(none))) memcpy((void*)(c + kDrawn), s.drawn, sizeof(s.drawn));
}
template <class F> static void EachObject(F f) {
    const uintptr_t* const list = (const uintptr_t*)mem::ReadOr<uintptr_t>(g_objectsAt, 0);
    const int n = mem::ReadOr<int>(g_objectsAt + 8, 0);
    for (int i = 0; list && i < n; ++i) if (const uintptr_t p = list[2 * (size_t)i]) f(p);
}
struct Stage {                                                  // the places that are filled, and the things; both by address
    std::vector<std::pair<uintptr_t, uintptr_t>> places;
    std::vector<std::pair<uintptr_t, Stand>> props;
    bool operator==(const Stage& o) const {
        return places == o.places && props.size() == o.props.size() &&
               std::equal(props.begin(), props.end(), o.props.begin(), [](const auto& a, const auto& b) { return a.first == b.first && !(a.second != b.second); });
    }
};
template <class V> static const typename V::value_type* Lookup(const V& v, uintptr_t p) {
    const auto i = std::lower_bound(v.begin(), v.end(), p, [](const auto& x, uintptr_t q) { return x.first < q; });
    return i != v.end() && i->first == p ? &*i : nullptr;
}
static char KindOf(uintptr_t p) {                               // 1 a place in a film, 2 a thing of the stage
    static std::unordered_map<uintptr_t, char> kinds;           // by vtable
    const uintptr_t v = *(const uintptr_t*)p;
    auto k = kinds.find(v);
    if (k == kinds.end()) {
        const char is = Named(v, ".?AVUSeqVar_Object@@") || Named(v, ".?AVUSeqVar_ObjectVolume@@") ? 1 :
                        Named(v, ".?AVAMKInteractableActor@@") || Named(v, ".?AVASkeletalMeshActor@@") || Named(v, ".?AVAInterpActor@@") ? 2 : 0;
        k = kinds.emplace(v, is).first;
    }
    return k->second;
}
// The list has room for a million objects; some 70000 are there and 2000 are ours. Going back and the first point of a fight look at all of them (some
// milliseconds); the points after that, many times a second, at those known so far and at the next part of the list: once round takes ten seconds.
struct Ours { int index; uintptr_t p; };
static std::vector<Ours> g_ours;
static std::unordered_set<uintptr_t> g_oursSet;
static int g_lookAt = 0;
static void FindOurs(int most) {                                // looks at that many more entries of the list; 0: at all, from the beginning
    const uintptr_t* const list = (const uintptr_t*)mem::ReadOr<uintptr_t>(g_objectsAt, 0);
    const int n = mem::ReadOr<int>(g_objectsAt + 8, 0);
    if (!list || n <= 0) { g_ours.clear(); g_oursSet.clear(); return; }
    size_t left = 0;
    for (const Ours& o : g_ours) if (most && o.index < n && list[2 * (size_t)o.index] == o.p && KindOf(o.p)) g_ours[left++] = o; else g_oursSet.erase(o.p);
    g_ours.resize(left);
    if (!most) { g_oursSet.clear(); g_lookAt = 0; }
    for (int k = most && most < n ? most : n; k-- > 0; ++g_lookAt) {
        if (g_lookAt >= n) g_lookAt = 0;
        const uintptr_t p = list[2 * (size_t)g_lookAt];
        if (p && KindOf(p) && g_oursSet.insert(p).second) g_ours.push_back({g_lookAt, p});
    }
}
static std::shared_ptr<const Stage> g_lastStage;
static std::shared_ptr<const Stage> KeepStage(bool all) {
    FindOurs(all ? 0 : 6000);
    auto s = std::make_shared<Stage>();
    for (const Ours& o : g_ours) {
        if (KindOf(o.p) == 2) s->props.push_back({o.p, StandOf(o.p)});
        else if (const uintptr_t in = *(const uintptr_t*)(o.p + kInPlace)) s->places.push_back({o.p, in});
    }
    std::sort(s->places.begin(), s->places.end());
    std::sort(s->props.begin(), s->props.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (!g_lastStage || !(*g_lastStage == *s)) g_lastStage = s;  // mostly nothing has moved: one copy for all of these points
    return g_lastStage;
}
static void PutStageBack(const Stage& to, bool tell) {
    FindOurs(0);
    std::vector<std::pair<uintptr_t*, uintptr_t>> places;
    std::unordered_set<uintptr_t> wanted, there;
    int moved = 0;
    for (const Ours& o : g_ours) {
        if (KindOf(o.p) == 2) { const auto* const k = Lookup(to.props, o.p); if (k && StandOf(o.p) != k->second) { PutStand(o.p, k->second); ++moved; } continue; }
        uintptr_t& in = *(uintptr_t*)(o.p + kInPlace);
        const auto* const k = Lookup(to.places, o.p);
        const uintptr_t was = k ? k->second : 0;
        if (in != was) { places.push_back({&in, was}); if (was) wanted.insert(was); }
    }
    if (!wanted.empty()) EachObject([&](uintptr_t p) { if (wanted.count(p)) there.insert(p); });   // a figure can be gone since
    for (auto& x : places) *x.first = there.count(x.second) ? x.second : 0;
    if (tell && (!places.empty() || moved)) Log("replay: put back %d places in films, %d things of the stage", (int)places.size(), moved);
}

// A change of the stage cannot be undone: the game throws the old arena away. So there is none during a takeover, as with the match option
// STAGE TRANSITIONS off: the hit that would do it knocks down like anywhere else. Game info +30 the match, +D430 no stage
// transitions in it: the game's own check (898280) reads it at every such hit, and it is part of what the game keeps and restores.
static int g_transitions = -1;                                  // what it was
static uintptr_t TransitionsAt() { const uintptr_t g = ij2::GameInfo(), st = g ? mem::ReadOr<uintptr_t>(g + 0x30, 0) : 0; return st ? st + 0xD430 : 0; }
static void Transitions(bool allowed) {
    const uintptr_t at = TransitionsAt();
    if (!at) { g_transitions = -1; return; }
    if (!allowed) {
        const int now = mem::ReadOr<int>(at, 0);
        if (g_transitions < 0) { g_transitions = now; Log("replay: stage transitions off (were %s)", now ? "off" : "on"); }
        if (now != 1) mem::Write<int>(at, 1);
    } else if (g_transitions >= 0) { mem::Write<int>(at, g_transitions); g_transitions = -1; }
}

// THE CAMERA follows the fighters smoothly and is not part of what the game restores: from where the try ended it would glide over for half a second.
// The game's "FightCamera" (MKFGCameraObj, 1058 bytes): game info +B8, +50 a handle, +10 the object.
// Only its numbers: where it stands, where it is heading, the frame around the fighters, distances and speeds. Its lists and pointers stay.
static constexpr struct { short at, size; } kCameraParts[] = {{0x300, 0x30}, {0x4D0, 0x2C}, {0x5C4, 0x60}, {0x634, 0x18}, {0x6D0, 0x30}, {0x7C8, 0x48}, {0x84C, 4},
                                                          {0x870, 0xC}, {0x948, 8}, {0x978, 0x18}, {0x9A8, 0x14}};
static uint8_t* FightCamera() {
    const uintptr_t g = ij2::GameInfo(), list = g ? mem::ReadOr<uintptr_t>(g + 0xB8, 0) : 0, c = list ? mem::ReadOr<uintptr_t>(list + 0x60, 0) : 0;
    return c && Named(mem::ReadOr<uintptr_t>(c, 0), ".?AUMKFGCameraObj@@") ? (uint8_t*)c : nullptr;
}
static constexpr int CameraBytes() { int n = 0; for (const auto& c : kCameraParts) n += c.size; return n; }
struct View3 { uint8_t* camera = nullptr; uint8_t was[CameraBytes()]; };
template <class F> static void CameraParts(View3& v, F f) { int n = 0; for (const auto& c : kCameraParts) { f(v.camera + c.at, v.was + n, c.size); n += c.size; } }
static void KeepCamera(View3& v) {
    v.camera = FightCamera();
    if (v.camera) CameraParts(v, [](uint8_t* there, uint8_t* here, int n) { memcpy(here, there, n); });
}
static void PutCameraBack(View3& v) {
    if (v.camera && v.camera == FightCamera()) CameraParts(v, [](uint8_t* there, uint8_t* here, int n) { memcpy(there, here, n); });
}

// WHERE THE FIGHTERS LOOK. The head follows the opponent smoothly (fighter +340: MKCharacterHeadTrackingInterface), and the game's save leaves that
// out. It is not only for the eye: the fighters push each other by where their bones are, the head's too, so a jump could end some ten thousandths
// further than it did, and a hit much later miss. Only its numbers: how fast, where it looks and wants to look, what it is doing; its handles stay.
// +68 the handle (+20) of the layer that turns the bones, +58 how much; +88 the handle (+18) of what it turns them to, from +1C on.
static constexpr struct { short at, size; } kHeadParts[] = {{0x34, 0x24}, {0xB8, 0x14}, {0xDC, 8}, {0xF0, 8}, {0x118, 0x4C}, {0x1B0, 4}, {0x1C0, 0x10}};
static constexpr int kHead = 0x340, kLayer = 0x68, kTask = 0x88, kWeight = 0x58, kPlaceAt = 0x1C, kPlaceBytes = 0x24;
static constexpr int HeadBytes() { int n = 0; for (const auto& c : kHeadParts) n += c.size; return n; }
struct Head { uintptr_t at = 0, layer = 0, task = 0; float weight = 0; uint8_t place[kPlaceBytes], was[HeadBytes()]; };
static uintptr_t Held(uintptr_t p, int at, const char* type) { const uintptr_t o = p ? mem::ReadOr<uintptr_t>(p + at, 0) : 0; return o && Named(mem::ReadOr<uintptr_t>(o, 0), type) ? o : 0; }
static Head HeadOf(int player) {
    Head h;
    h.at = Held(ij2::GetObj(player), kHead, ".?AUMKCharacterHeadTrackingInterface@@");
    h.layer = Held(Held(h.at, kLayer, ".?AUMKIKLayerHandle@@"), 0x20, ".?AVFIKLayer@@");
    h.task = Held(Held(h.at, kTask, ".?AUMKIKTargetHandle@@"), 0x18, ".?AVFIKSolverTask@@");
    return h;
}
template <class F> static void HeadParts(Head& h, F f) {
    int n = 0;
    if (h.at) for (const auto& c : kHeadParts) { f((void*)(h.at + c.at), h.was + n, c.size); n += c.size; }
    if (h.layer) f((void*)(h.layer + kWeight), &h.weight, sizeof(float));
    if (h.task) f((void*)(h.task + kPlaceAt), h.place, kPlaceBytes);
}
static void KeepHeads(Head (&h)[2]) {
    for (int i = 0; i < 2; ++i) { h[i] = HeadOf(i); HeadParts(h[i], [](void* there, void* here, size_t n) { memcpy(here, there, n); }); }
}
static void PutHeadsBack(Head (&h)[2]) {
    for (int i = 0; i < 2; ++i) {
        const Head now = HeadOf(i);
        if (now.at != h[i].at) continue;
        if (now.layer != h[i].layer) h[i].layer = 0;
        if (now.task != h[i].task) h[i].task = 0;
        HeadParts(h[i], [](void* there, void* here, size_t n) { memcpy(there, here, n); });
    }
}

// THE CLOCKS. The game puts back its time (+90, +94 of the world), not the other two: +98 and +9C run on over any jump. A move that asks one
// of them how long it has been going gets a slightly different answer when the number is larger, and ends a hair beside where it did.
static constexpr int kClocks = 0x98;
struct Clocks { float at[2]; };
static uintptr_t (*f_World)() = nullptr;
static float* ClocksNow() {
    static uintptr_t kind = 0;
    const uintptr_t w = f_World ? f_World() : 0, vt = w ? *(const uintptr_t*)w : 0;
    if (!vt || (vt != kind && !Named(vt, ".?AVUWorld@@"))) return nullptr;
    kind = vt;
    return (float*)(w + kClocks);
}
static void KeepClocks(Clocks& c) { if (const float* const now = ClocksNow()) memcpy(c.at, now, sizeof(c.at)); else c.at[0] = -1; }
static void PutClocksBack(const Clocks& c) { if (float* const now = c.at[0] >= 0 ? ClocksNow() : nullptr) memcpy(now, c.at, sizeof(c.at)); }

// WHAT THEY SAY. See spoken.h.
static spoken::Talk g_talk;
static void* (*o_CopyTalk)(void* to, const void* from) = nullptr;   // 79CCA0: only the choice of a line for a clash calls it, when it dropped one
static bool WantLines();
static void* h_CopyTalk(void* to, const void* from) {
    if (WantLines() && to != from) g_talk.Swapped(to);
    return o_CopyTalk(to, from);
}

// SAVE POINTS. One for each save in the game's list, the newest first and in the same order: what the save itself does not hold.
struct Point {
    Reading reading; std::shared_ptr<const Look> look; std::shared_ptr<const Stage> stage; View3 view; Head heads[2]; Clocks clocks; spoken::Kept said; };
static bool g_canScrub = false;                                 // the game's list of saves is as expected
static scrub::Marks g_marks;
static std::deque<Point> g_points;
static bool g_fresh = false;                                    // no point of this fight yet: the things of its stage are not known
static bool g_keeping = false;                                  // a replay is watched: we decide what is saved, and the list is ours
static std::atomic<bool> g_stageChange{false};
static std::atomic<int> g_superBy{0};                           // whose super runs, until it is over
static scrub::Scrub g_scrub;
static bool g_noRoom = false;
static View::Edge g_edge = View::Edge::None;                    // why there is nothing older
static uint32_t g_first = 0, g_furthest = 0;                    // frames: the fight's first one that was kept, the last one he has seen

static bool WantLines() { return g_keeping || g_taken; }
static void Final(uint8_t* s) { *(uint32_t*)(s + 0x14) = *(uint32_t*)(s + 0x18) = *(uint32_t*)(s + 0x1C) = Frame(); }   // the last frame that is final: what is shown on the HUD waits for it
static void Lose(int n) { g_marks.Pop(n); for (int i = 0; i < n && !g_points.empty(); ++i) g_points.pop_front(); }
static bool Matches(const uint8_t* s) {                         // is our list still that of the game?
    if (g_marks.Count() == ring::Count(s) && g_points.size() == (size_t)g_marks.Count()) return true;
    if (g_marks.Count()) Log("replay: %d save points, the game has %d - starting again", g_marks.Count(), ring::Count(s));
    g_marks.Clear(); g_points.clear();
    for (int i = ring::Count(s); i-- > 0;) { g_marks.Push(0, false); g_points.push_front(Point()); }
    return false;
}
// WHAT RESTS. The game leaves figures and things that have been still for longer than its own few frames out of a save, and keeps what they were like
// with themselves, once: when it goes back that is what they get. Going back further they would get something from later, or, when they move, nothing.
// So everything says it was used just now, and each save holds all of it. +544 the last frame a figure was used, +B9C a thing.
static void SayUsed(uint8_t* saver) {
    static std::unordered_map<uintptr_t, char> kinds;
    const uintptr_t* const list = *(const uintptr_t* const*)saver;
    const uint32_t frame = Frame();
    for (int i = 0, n = *(const int*)(saver + 8); i < n; ++i) {
        const uintptr_t vt = list[i] ? *(const uintptr_t*)list[i] : 0;
        auto k = kinds.find(vt);
        if (k == kinds.end()) k = kinds.emplace(vt, Named(vt, ".?AUDCF2InteractableObj@@") ? 2 : Named(vt, ".?AUGameplaySkeletalObj@@") || Named(vt, ".?AUDCF2TagAssistObj@@") || Named(vt, ".?AUGameplayFamiliarObj@@") ? 1 : 0).first;
        if (k->second) *(uint32_t*)(list[i] + 0x544) = frame;
        if (k->second == 2) *(uint32_t*)(list[i] + 0xB9C) = frame;
    }
}
static void Save(uint8_t* s, bool lands, Point p) {
    const int room = ring::Room(s);
    SayUsed(s);
    o_Save(s, 1);
    ring::Saved();
    g_marks.Push(Frame(), lands); g_points.push_front(std::move(p));
    g_marks.Keep(room); while ((int)g_points.size() > room) g_points.pop_back();
}
static bool KeepPoint(uint8_t* p, bool all) {
    uint8_t* const s = Saver();
    if (!s || !*(uint8_t**)(p + kFile) || !*(uint8_t**)(p + kFile + 8)) return false;
    if (!s[kSaving]) { f_StartSaving(); Log("replay: the game does not save this match - switched on (%d)", s[kSaving]); }
    if (!s[kSaving]) return false;
    Matches(s);
    Point x;
    x.reading = KeepReading(p);
    Look look = LookNow();
    x.look = !g_points.empty() && g_points[0].look && g_points[0].look->list[0] == look.list[0] && g_points[0].look->list[1] == look.list[1] ? g_points[0].look : std::make_shared<const Look>(std::move(look));
    x.stage = KeepStage(all);
    KeepCamera(x.view);
    KeepHeads(x.heads);
    KeepClocks(x.clocks);
    x.said = g_talk.Keep(g_points.empty() ? nullptr : &g_points[0].said);
    Save(s, true, std::move(x));
    return true;
}
static bool GoTo(uint8_t* rollback, uint8_t* p, int i, bool again, bool tell) {   // the i-th newest point; again: it can be gone to once more
    uint8_t* const s = Saver();
    if (!s || !Matches(s) || i < 0 || i >= g_marks.Count() || !g_marks.Lands(i)) return false;
    const uint32_t frame = g_marks.Frame(i);
    Point to = g_points[i];
    ij2::SetFrozen(false); ij2::ApplyFreeze();                 // the game restores nothing while the fight stands still
    PutLookBack(*to.look);
    Save(s, false, Point());                                    // what was made and destroyed since the newest save
    uint32_t& threads = *(uint32_t*)(s + 0x2C);
    const uint32_t many = threads;
    threads = 0;                                                // one thing after the other: the engine is on the list twice
    f_Restore(rollback, i + 1);
    threads = many;
    if (Frame() != frame) { Log("replay: going to frame %u failed, it is %u", frame, Frame()); Matches(s); return false; }
    Lose(i + 1);
    g_marks.Spent(0);                                           // the game can go back to a save once
    s[kBusy] = 1; f_Forget(s); s[kBusy] = 0;                    // what was made since then goes now: the game would keep it for a repeat that never comes
    PutStageBack(*to.stage, tell);
    PutCameraBack(to.view);
    PutHeadsBack(to.heads);
    PutClocksBack(to.clocks);
    if (to.said.lines && !g_talk.Put(to.said)) Log("replay: what the fighters say next could not be put back");
    PutReading(p, to.reading);
    if (again) Save(s, true, to);
    return true;
}

static bool TakeOver(uint8_t* p) {
    if (!g_keeping) { g_marks.Clear(); g_points.clear(); }     // the game has saved since
    if (!KeepPoint(p, true)) return false;
    g_look = *g_points[0].look;
    g_moment = Frame();
    g_play = p; g_before = 0;
    Log("replay: P%d taken over at frame %u", g_model.Player(), Frame());
    return true;
}
static bool GoBack(uint8_t* rollback, bool again) {
    if (!g_play) return false;
    const uint32_t was = Frame();
    LARGE_INTEGER f, a, b;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
    if (!GoTo(rollback, g_play, g_marks.Find(g_moment), again, true) || Frame() != g_moment) { Log("replay: going back from frame %u to %u failed", was, g_moment); return false; }
    g_before = 0;
    QueryPerformanceCounter(&b);
    Log("replay: %s, frame %u -> %u (%.1f s back) in %.2f ms", again ? "again" : "control given back", was, Frame(), (was - Frame()) / 60.0, (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart);
    return true;
}

// While a replay is watched: a point every few frames. Not in a cutscene, between health bars or with a fighter who does not look as usual
// (after a clash): the game could not go back there.
static void StopKeeping(const char* why) {
    if (!g_keeping) { if (g_down) ring::Close(); return; }
    g_keeping = false;
    if (uint8_t* const s = Saver()) { Log("replay: %d save points given back (%s)", ring::Count(s), why); ring::Shrink(s); Final(s); }
    if (g_down) ring::Close();
    g_marks.Clear(); g_points.clear(); g_lastStage.reset();
    g_talk.Forget();
}
static bool FightRuns() {                                       // the clock has moved, or there is none
    static int first = -1;
    static uint32_t from = 0, last = 0;
    const uint32_t f = Frame();
    const int now = mem::ReadOr<int>(ij2::GameInfo() + kClock, 0);
    if (first < 0 || f < last || f > last + 60) { first = now; from = f; }
    last = f;
    return now != first || f - from > 900;
}
static bool RoomLeft() {                                        // places for objects, and memory: the PC should not suffer
    if (ring::FreePlaces() < 700) return false;
    static uint32_t n = 0;
    if (n++ % 16) return true;
    MEMORYSTATUSEX m = {sizeof(m)};
    return !GlobalMemoryStatusEx(&m) || (m.ullAvailPhys > 1000ull << 20 && m.ullAvailPageFile > 2000ull << 20);
}
static void KeepPoints(uint8_t* p, bool good) {
    uint8_t* const s = Saver();
    if (!s) return;
    if (!s[kSaving] && !FightRuns()) return;                    // the game does it itself from the first second of a fight. If we did before, its own objects would be on the list twice
    if (!g_keeping) {
        if (!g_canScrub || g_noRoom || !good || !ring::Grow(s)) return;
        g_keeping = g_fresh = true;
        if (g_edge != View::Edge::Stage) { g_edge = View::Edge::Start; g_first = Frame(); }
        if (g_furthest < Frame()) g_furthest = Frame();
        Log("replay: keeping save points from frame %u, room for %d", Frame(), ring::Room(s));
    }
    const uint32_t f = Frame(), last = g_marks.Count() ? g_marks.Frame(0) : 0;
    if (f < last) { g_edge = View::Edge::None; g_furthest = 0; return StopKeeping("it starts over"); }
    if (f > g_furthest) g_furthest = f;
    if (!RoomLeft()) {                                          // the oldest quarter goes
        const int keep = ring::Count(s) * 3 / 4;
        Log("replay: little room at frame %u (%d places for objects) - the oldest %d of %d save points go", f, ring::FreePlaces(), ring::Count(s) - keep, ring::Count(s));
        if (keep < 20) { g_noRoom = true; return StopKeeping("no room"); }
        g_edge = View::Edge::Memory;
        ring::Drop(s, keep); g_marks.Keep(keep); while ((int)g_points.size() > keep) g_points.pop_back();
    }
    if (!good || (g_marks.Count() && g_marks.Lands(0) && f < last + scrub::kEvery)) return;
    if (!KeepPoint(p, g_fresh)) return;
    g_fresh = false;
    for (int i; (i = g_marks.Thin()) >= 0;) { ring::FreeData(s, i); g_marks.Spent(i); }
}

// ---- the line at the bottom of a replay
static void InfoLine() {
    g_inInfo = true;
    o_Info(nullptr, g_shown ? 1 : 0);
    g_inInfo = false;
}
static std::wstring Line(const wchar_t* game) {
    const bool kb = gin::Current() == glyph::Family::Keyboard;
    const std::wstring l3 = kb ? L"[vk78_INT]" : L"[LThumb]", r3 = kb ? L"[vk79_INT]" : L"[RThumb]";
    if (g_model.Taken()) return L"[Select] RETRY     " + (g_model.Player() == 1 ? l3 : r3) + L" GIVE CONTROL BACK";
    std::wstring t = game ? game : L"";
    if (g_shown && !g_down && g_canScrub) t += std::wstring(L"     ") + gin::Trigger(false) + L" REWIND     " + gin::Trigger(true) + L" FAST FORWARD";
    if (g_shown && !g_down) t += L"     " + l3 + L" TAKE OVER P1     " + r3 + L" TAKE OVER P2";
    return t;
}
static void h_Info(void* x, int shown) {
    g_shown = shown != 0;
    g_inInfo = true;
    o_Info(x, shown);
    g_inInfo = false;
}
static void h_InfoText(void* screen, const wchar_t* text) {
    if (!g_inInfo || !Current()) return o_InfoText(screen, text);
    const std::wstring t = Line(text);
    o_InfoText(screen, t.c_str());
}
static void h_InfoKey(uint8_t* self, uint8_t* pad) { if (!g_taken) o_InfoKey(self, pad); }   // during a takeover X is an attack

// ---- once per picture
static std::atomic<uint32_t> g_goTo{0};                         // test builds
static uint32_t g_changeAt = 0;
static bool g_changeSeen = false, g_wasScene = false;
static int g_wasExtra = 0;                                      // ticks on top in the last picture
static scrub::Settled g_settled;
static bool g_steady = false;                                   // the fight has been going on for a moment
// The game runs [extra] + 1 ticks in one picture (1FE1E10). After each of them: what must not be followed by more in the same picture.
static std::atomic<uint32_t> g_super{0};                        // a super began at this frame, or a throw into another part of the stage
static void AfterTick(int* total, int done) {                   // total: of this picture
    static float had[2] = {};
    static uint32_t last = 0;
    static bool scene = false;
    const uint32_t f = Frame();
    static uint32_t from = 0, busy = 0;
    bool stop = g_stageChange && g_super == f, now = false;
    const bool over = !ij2::GameInfo() || (mem::ReadOr<uint32_t>(ij2::GameInfo() + kFlags, 0) & (kMatchOver | kRoundOver));
    if (f < from) g_superBy = 0;                                // gone back to before it
    for (int i = 0; i < 2; ++i) {
        const uintptr_t o = ij2::GetObj(i), info = o ? mem::ReadOr<uintptr_t>(o + 0xA20, 0) : 0;
        const float meter = info ? mem::ReadOr<float>(info + 0x334, 0) : 0;
        if (f == last + 1 && had[i] - meter > 0.98f) { g_super = from = busy = f; g_superBy = i + 1; stop = true; }      // all four bars at once
        had[i] = meter;
        const uint32_t state = o ? mem::ReadOr<uint32_t>(o + kFighterState, 0) : 0;
        now = now || (state & kCutscene);
        if (g_superBy == i + 1) { if ((state & kInMove) && !over) busy = f; else if (f > busy + 3) g_superBy = 0; }
    }
    if (f == last + 1 && now && !scene) stop = true;            // a cutscene begins: throw into the next part of the stage, clash
    scene = now; last = f;
    if (stop && *total > done + 1) *total = done + 1;           // one more: the picture's last tick is a special one, it has to know that it is
}
static uintptr_t g_tickEnd = 0;                                 // where that loop goes on
static void (*o_TickEnd)(void*) = nullptr;                      // 16E68B0, the last call in it
static void h_TickEnd(void* self) {
    o_TickEnd(self);
    if (!Current() || g_down || (uintptr_t)__builtin_return_address(0) != g_tickEnd) return;
    uintptr_t* at = (uintptr_t*)__builtin_frame_address(0);
    for (int i = 0; i < 64; ++i, ++at) if (*at == g_tickEnd) { uint8_t* const sp = (uint8_t*)(at + 1); AfterTick((int*)(sp + 0x4C), *(int*)(sp + 0x48)); return; }
}
static void Scrub(uint8_t* rollback, uint8_t* p, const takem::In& in) {
    const uint32_t super = g_super.exchange(0);
    const bool later = g_stageChange && super && g_wasExtra && g_keeping && g_stageChange.exchange(false);     // first back to before it (see scrub::Scrub::Step): it comes again
    if (g_stageChange.exchange(false) && !g_taken) { StopKeeping("the stage changes"); g_edge = View::Edge::Stage; g_changeAt = Frame() ? Frame() : 1; g_changeSeen = false; }
    if (g_changeAt) { if (in.scene) g_changeSeen = true; else if (g_changeSeen || Frame() - g_changeAt > 240) g_changeAt = 0; }
    const bool watch = in.replay && !g_down && g_model.Now() == State::Watch;
    if (g_keeping && in.scene && !g_wasScene) g_marks.Cutscene(Frame());
    g_wasScene = in.scene;
    scrub::In x;
    x.on = watch && g_keeping; x.paused = in.paused; x.scene = in.scene || g_changeAt; x.super = super; x.held = in.held; x.frame = Frame(); x.oldest = g_marks.Oldest(); x.ms = in.ms;
    scrub::Out o = g_scrub.Step(x);
    g_wasExtra = 0;
    if (later && !o.back) g_stageChange = true;
    if (const uint32_t to = g_goTo.exchange(0)) { o.back = watch && g_keeping; o.to = to; }
    if (!watch || in.paused) return;
    if (o.back) {
        const int i = g_marks.Find(o.to);
        if (i >= 0) {                                           // at the first one again and again: standing still would swallow a press
            LARGE_INTEGER f, a, b;
            QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
            const uint32_t was = Frame();
            g_haveStep = false;
            if (!GoTo(rollback, p, i, true, false)) { StopKeeping("a jump failed"); return; }
            g_after = p;
            QueryPerformanceCounter(&b);
            if (g_cfg.testCommands) Log("replay: back %u -> %u in %.2f ms", was, Frame(), (b.QuadPart - a.QuadPart) * 1000.0 / f.QuadPart);
        }
        return;
    }
    if (o.extra > 0 && g_extraAt) *(int*)g_extraAt = g_wasExtra = o.extra;
    g_steady = g_settled.Step(in.canTake && !in.scene && !g_changeAt && g_usual.Known() && LookNow().Same(g_usual), Frame());
    KeepPoints(p, g_steady);
}
static void Show(const takem::Model& m) {
    View v;
    v.state = m.Now(); v.why = m.Reason(); v.player = m.Player(); v.tries = m.Tries(); v.countLeft = m.CountLeft(); v.seconds = m.SecondsLeft();
    v.leaving = m.Leaving(); v.waiting = m.Waiting() != 0;
    if (v.waiting) v.player = m.Waiting();
    if (v.player) {
        const uintptr_t info = ij2::GetInfo(v.player - 1);
        const std::string id = info ? ij2::CharName(info) : "";
        for (int i = 0; i < pick::kCharCount; ++i) if (!_stricmp(pick::kChars[i].id, id.c_str())) v.who = pick::kChars[i].name;
        v.retryKey = gin::Label(glyph::Button::Back);
        v.giveKey = gin::Current() == glyph::Family::Xbox ? (v.player == 1 ? "LS" : "RS") : gin::Label(v.player == 1 ? glyph::Button::L3 : glyph::Button::R3);   // LS, RS: as in the game's line below
    }
    if (g_keeping && v.state == State::Watch && !v.player) {
        const uint32_t f = Frame(), oldest = g_marks.Oldest();
        v.scrub = g_scrub.Now() == scrub::Dir::Back ? -1 : g_scrub.Now() == scrub::Dir::Forward ? 1 : 0;
        v.speed = g_scrub.Speed(); v.scrubWaits = g_scrub.Waiting();
        if (g_scrub.AtStart()) v.edge = g_edge;
        v.time = f > g_first ? (f - g_first) / 60.f : 0;
        if (oldest != scrub::kNever && g_furthest > oldest && f >= oldest) v.part = f < g_furthest ? (float)(f - oldest) / (g_furthest - oldest) : 1;
    }
    std::lock_guard<std::mutex> l(g_mtx);
    g_view = v;
}
static void h_Picture(uint8_t* rollback) {
    o_Picture(rollback);
    uint8_t* const p = Current();
    const bool over = !p || *(int*)(p + kEnded);
    if (over || g_down) StopKeeping(over ? "the replay is over" : "the mod is reloaded");
    if (!p && g_model.Now() == State::Off) { g_ask = 0; g_superBy = 0; g_super = 0; g_skipTo = 0; g_goTo = 0; g_usual = Look(); g_after = nullptr; g_noRoom = false; g_edge = View::Edge::None; g_furthest = 0; g_changeAt = 0; g_stageChange = false; return; }
    takem::In in;
    in.replay = !over && (!g_play || g_play == p);
    in.paused = ij2::GamePaused();
    in.frame = Frame();
    in.clock = ij2::GameInfo() ? mem::ReadOr<int>(ij2::GameInfo() + kClock, 0) : 0;
    in.ms = GetTickCount64();
    in.held = Held() | (g_taken ? 0 : gin::KeyTriggers());
    in.ask = (Ask)g_ask.exchange(0);
    if (g_takeAt && in.frame >= g_takeAt) { g_takeAt = 0; in.ask = g_takeWho == 2 ? Ask::Take2 : Ask::Take1; }
    const uint32_t flags = ij2::GameInfo() ? mem::ReadOr<uint32_t>(ij2::GameInfo() + kFlags, 0) : 0;
    in.ko = (flags & kMatchOver) != 0;
    for (int i = 0; i < 2; ++i) if (const uintptr_t o = ij2::GetObj(i)) in.scene = in.scene || (mem::ReadOr<uint32_t>(o + kFighterState, 0) & kCutscene);
    in.scene = in.scene || g_superBy;                       // from its first frame on: right before its cutscene there is no way back either
    in.canTake = !g_down && in.frame > 30 && !(flags & (kMatchOver | kRoundOver)) && ij2::GetObj(0) && ij2::GetObj(1);
    in.between = !g_down && in.frame > 30 && (flags & (kMatchOver | kRoundOver)) == kRoundOver;
    if (in.paused) g_hands.Menu(in.held);
    if (!g_usual.Known() && in.canTake && !in.scene) g_usual = LookNow();
    if ((in.held & (takem::kL3 | takem::kR3 | takem::kBack | takem::kA | takem::kB)) || in.ask != Ask::None || g_model.Leaving() || g_model.Waiting())   // else nobody asks
        in.ready = g_model.Taken() ? LookNow().Same(g_look) : g_steady && LookNow().Same(g_usual);
    const State was = g_model.Now();
    const Do what = g_model.Step(in);
    auto drop = [&] { in.replay = false; g_model.Step(in); g_play = nullptr; };
    switch (what) {
    case Do::Take1: case Do::Take2: if (!TakeOver(p)) { Log("replay: this moment cannot be kept"); drop(); } break;
    case Do::Retry: if (!GoBack(rollback, true)) drop(); break;
    case Do::End: g_haveStep = false; GoBack(rollback, false); g_after = g_play; g_play = nullptr; g_watchEnd = true; break;
    case Do::Drop: Log("replay: gone during a takeover"); g_play = nullptr; break;
    default: break;
    }
    if (was != g_model.Now()) Log("replay: state %d -> %d, frame %u%s", (int)was, (int)g_model.Now(), Frame(), g_model.Reason() == takem::Why::KO ? " (KO)" : g_model.Reason() == takem::Why::Time ? " (time)" : "");
    g_taken = g_model.Taken();
    gin::SetFightKeys(g_taken);
    Transitions(!g_taken);
    if (const uint32_t to = g_skipTo) {
        const int left = (int)(to - Frame());
        if (!p || g_model.Now() == State::Off || left <= 0 || g_taken) { g_skipTo = 0; Log("replay: skipped to frame %u", Frame()); }
        else if (g_extraAt) *(int*)g_extraAt = left > 8 ? 7 : left - 1;
    }
    Scrub(rollback, p, in);
    if (what != Do::None || g_model.Still() != g_still) {
        g_still = g_model.Still();
        ij2::SetFrozen(g_still); ij2::ApplyFreeze();        // or the tick that comes next would run without him
    }
    if (g_watchEnd && p && *(int*)(p + kEnded)) { g_watchEnd = false; Log("replay: ended at frame %u, mismatch %d", Frame(), *(int*)(p + 0x110)); }
    const int text = p ? (g_model.Taken() ? 1 + g_model.Player() : 1) : 0, labels = gin::Changes();
    if (text != g_textFor || (text && labels != g_labels)) { g_textFor = text; g_labels = labels; if (text) InfoLine(); }
    Show(g_model);
}

static void h_Sync(uint8_t* self, uint32_t id, uint32_t* data, int size, int x) {
    if (self != g_play || !g_taken) return o_Sync(self, id, data, size, x);
    const int player = id == kP1 ? 1 : id == kP2 ? 2 : 0;
    if (!player) return;                                    // the rest is decided by the fight itself now
    o_Sync(self, id, data, size, x);                        // the presses of both keep their place in the file
    if (player != g_model.Player()) return;
    const uint32_t w = g_still || !g_model.HandsOn() ? 0 : g_hands.Word(Held());
    data[0] = g_before; data[1] = g_before = w;
}
// What a try leaves behind (effects, after a few clashes) draws random numbers of its own, and the replay stops at the first one that is not the
// recorded one. Positions and all else are compared as ever; only the generator is put back in step: from the last number that was right, draw
// until the recorded one comes.
static const int kRandomSize = 0x9D8;
static uint8_t* g_random = nullptr;                             // 48DDE80, a Mersenne twister
static uint32_t (*f_Draw)(uint8_t* random) = nullptr;           // 22551A0
static uint8_t g_inStep[kRandomSize];
static void KeepRandomInStep(uint8_t* self, uint32_t* data) {
    uint8_t* const file = *(uint8_t**)(self + kChecks);
    if (!file || *(int*)(self + kEnded) || (*(int (***)(uint8_t*))file)[0x90 / 8](file)) return;
    const auto read = (*(void (***)(uint8_t*, void*, int))file)[1];
    uint8_t place[kPlaceSize];
    memcpy(place, file + kPlace, sizeof(place));                // where it is in the file: +68 or +70, by the kind of reader
    uint32_t id = 0, want = 0;
    read(file, &id, 4);
    if (id == kRandom) read(file, &want, 4);
    memcpy(file + kPlace, place, sizeof(place));
    if (id == kRandom && want != *data && g_haveStep) {
        uint8_t now[kRandomSize];
        memcpy(now, g_random, kRandomSize); memcpy(g_random, g_inStep, kRandomSize);
        int n = 0;
        while (n < 200 && f_Draw(g_random) >> 1 != want) ++n;
        if (n < 200) *data = want; else memcpy(g_random, now, kRandomSize);
        Log("replay: random numbers out of step at frame %u - %s", Frame(), n < 200 ? "put right" : "could not be put right");
    }
    g_haveStep = id == kRandom && want == *data;
    if (g_haveStep) memcpy(g_inStep, g_random, kRandomSize);
}

static uint32_t g_checkFrom = 0, g_checkTo = 0;                 // test builds: what is compared in these frames
static void h_Check(uint8_t* self, uint32_t id, void* data, int size) {
    if (self == g_play && g_taken) return;
    if (id == kRandom && size == 4 && g_random && g_after == self) KeepRandomInStep(self, (uint32_t*)data);
    const uint32_t f = g_cfg.testCommands ? Frame() : 0;
    const int was = f ? *(int*)(self + 0x110) : 0;
    o_Check(self, id, data, size);
    if (f && ((f >= g_checkFrom && f <= g_checkTo) || *(int*)(self + 0x110) != was)) {
        std::string t;
        char x[12];
        for (int i = 0; i + 4 <= size && i < 160; i += 4) { snprintf(x, sizeof(x), " %X", *(uint32_t*)((uint8_t*)data + i)); t += x; }
        if (id == 0xFF0006) for (int i = 0; i < 2; ++i) {      // the game does not compare health and power; tests do
            const uintptr_t o = ij2::GetObj(i), info = o ? mem::ReadOr<uintptr_t>(o + 0xA20, 0) : 0;
            snprintf(x, sizeof(x), " %X", mem::ReadOr<uint32_t>(o + 0xA40, 0)); t += x;
            snprintf(x, sizeof(x), " %X", info ? mem::ReadOr<uint32_t>(info + 0x334, 0) : 0); t += x;
            snprintf(x, sizeof(x), " %X", mem::ReadOr<uint32_t>(o + kFighterState, 0)); t += x;
        }
        Log("replay: check %X at frame %u, %d bytes, mismatch %d>%d:%s", id, f, size, was, *(int*)(self + 0x110), t.c_str());
    }
}
static void h_Save(uint8_t* saver, uint8_t force) {
    if (!g_taken && !g_keeping) return o_Save(saver, force);
    if (g_taken) return;
    ++*(int*)(saver + 0x10); Final(saver);
}   // we decide what is saved
static uint8_t h_Confirm(uint8_t* saver) { return g_taken || g_keeping ? 0 : o_Confirm(saver); }   // nothing is final while there is a way back
static int h_StageChange(uint8_t* a, uint8_t* b, uint8_t* c, uint8_t* d, void* e, void* f, void* g, void* h) {
    const int r = o_StageChange(a, b, c, d, e, f, g, h);
    if (r) { g_stageChange = true; g_super = Frame(); }
    return r;
}

// ---- three rows on top of the replay's pause menu. What they say and do depends on whether he has taken over; ids that are no function:
// without the mod they do nothing.
static const uint32_t kRowId[3] = {0xF1AB0011u, 0xF1AB0012u, 0xF1AB0013u};
static const char* const kRowKey[3] = {"FL_Replay1", "FL_Replay2", "FL_ReplayLab"};
static void h_BuildMenu() {
    using psel::Item;
    char name[24] = {};
    const uintptr_t n = (uintptr_t)script::Arg(1), items = (uintptr_t)script::Arg(2);   // (menu, name, rows, count, ...)
    const int count = (int)script::Arg(3);
    if (!g_down && n && mem::ReadRaw(n, name, sizeof(name) - 1) && (!strcmp(name, "PlaybackMenu") || !strcmp(name, "AIFighterReplayMenu")) && count > 0 && count < 8 && Playing()) {
        static Item* row[3] = {};                           // never freed: a menu may still show them when the mod is reloaded
        static Item** all[2] = {};
        static int turn = 0;
        if (!row[0]) {
            for (int i = 0; i < 3; ++i) {
                row[i] = new Item();
                row[i]->name = _strdup(kRowKey[i]); row[i]->description = _strdup("DefaultDescription"); row[i]->function = kRowId[i];
            }
            for (auto& a : all) a = (Item**)calloc(16, sizeof(Item*));
        }
        Item** const to = all[turn ^= 1];
        bool ok = true;
        for (int i = 0; i < 3; ++i) to[i] = row[i];
        for (int i = 0; i < count; ++i) ok = ok && mem::Read(items + 8 * i, to[3 + i]) && to[3 + i];
        if (ok) { script::SetArg(2, (uint64_t)(uintptr_t)to); script::SetArg(3, count + 3); }
        Log("replay: %s has %d rows%s", name, count, ok ? ", ours are on top" : " that cannot be read");
    }
    o_BuildMenu();
}
bool Row(uint32_t f) {
    if (g_down || !g_ready || !Playing()) return false;
    if (f == kRowId[2]) { pm::RowStarted(); return true; }
    if (f != kRowId[0] && f != kRowId[1]) return false;
    const bool first = f == kRowId[0];
    g_ask = (int)(g_taken ? (first ? Ask::Retry : Ask::End) : first ? Ask::Take1 : Ask::Take2);
    return script::Run(script::Hash("TryScreenExit"), {});   // closes the menu; the model waits for that
}
const wchar_t* OnTextKey(const char* key) {
    if (!key || strncmp(key, "FL_Replay", 9)) return nullptr;
    if (!strcmp(key, kRowKey[2])) return L"FRAME LAB";
    const bool first = !strcmp(key, kRowKey[0]);
    return g_taken ? (first ? L"RETRY" : L"GIVE CONTROL BACK") : first ? L"TAKE OVER P1" : L"TAKE OVER P2";
}

void PressKey(int player) { if (Playing()) g_ask = (int)(g_taken ? Ask::End : player == 2 ? Ask::Take2 : Ask::Take1); }
View GetView() { std::lock_guard<std::mutex> l(g_mtx); return g_view; }

void Command(const std::string& args) {
    std::istringstream s(args);
    std::string c;
    s >> c;
    if (c == "1" || c == "2") g_ask = (int)(c == "1" ? Ask::Take1 : Ask::Take2);
    else if (c == "retry") g_ask = (int)Ask::Retry;
    else if (c == "end") g_ask = (int)Ask::End;
    else if (c == "check") s >> g_checkFrom >> g_checkTo;                    // check <from> <to>: logs what the replay compares
    else if (c == "skip") { uint32_t f = 0; s >> f; g_skipTo = f; }          // skip <frame>: 8 times as fast; a cinematic on the way breaks the replay
    else if (c == "go") { uint32_t f = 0; s >> f; g_goTo = f; }              // go <frame>: to the save point before it
    else if (c == "at") s >> g_takeAt >> g_takeWho;                          // at <frame> <1|2>: take over exactly there
    else if (c == "meter") { int pl = 1; s >> pl; const uintptr_t o = ij2::GetObj(pl - 1), i = o ? mem::ReadOr<uintptr_t>(o + 0xA20, 0) : 0; if (i && g_taken) mem::Write<float>(i + 0x334, 1.f); }   // a full meter, to try a super in a takeover
    const uint8_t* const p = Current();
    const uint8_t* const v = Saver();
    const uintptr_t gi = ij2::GameInfo();
    Log("replay: %s | playing %d state %d taken %d frame %u clock %d fighters %X %X, ended %d mismatch %d, saving %d, flags %X, frozen %d", args.c_str(), p != nullptr, (int)GetView().state, (int)g_taken, Frame(), gi ? mem::ReadOr<int>(gi + kClock, 0) : 0, mem::ReadOr<uint32_t>(ij2::GetObj(0) + kFighterState, 0), mem::ReadOr<uint32_t>(ij2::GetObj(1) + kFighterState, 0),
        p ? *(const int*)(p + kEnded) : -1, p ? *(const int*)(p + 0x110) : -1, v ? v[kSaving] : -1, gi ? mem::ReadOr<uint32_t>(gi + kFlags, 0) : 0, (int)ij2::Frozen());
}

// test builds: where and how the game crashed
static LONG CALLBACK OnException(EXCEPTION_POINTERS* e) {
    static volatile LONG n = 0;
    const DWORD c = e->ExceptionRecord->ExceptionCode;
    if ((c == 0xC0000005 || c == 0xC0000374 || c == 0xC0000409 || c == 0x80000003) && InterlockedIncrement(&n) <= 4) {
        const uintptr_t b = mem::ModuleBase();
        const CONTEXT& r = *e->ContextRecord;
        std::string t;
        char x[40];
        for (int i = 0, k = 0; i < 700 && k < 30; ++i) {
            uint64_t v = 0;
            if (!mem::ReadRaw(r.Rsp + 8 * i, &v, 8)) break;
            if (v > b + 0x1000 && v < b + 0x30B0000) { snprintf(x, sizeof(x), " %llX", (unsigned long long)(v - b)); t += x; ++k; }
        }
        Log("replay: EXCEPTION %lX at rva %llX (address %llX) frame %u state %d rax %llX rcx %llX rdx %llX rbx %llX rdi %llX rsi %llX | stack%s", c, (unsigned long long)(r.Rip - b),
            (unsigned long long)(e->ExceptionRecord->NumberParameters > 1 ? e->ExceptionRecord->ExceptionInformation[1] : 0), Frame(), (int)g_model.Now(), (unsigned long long)r.Rax, (unsigned long long)r.Rcx,
            (unsigned long long)r.Rdx, (unsigned long long)r.Rbx, (unsigned long long)r.Rdi, (unsigned long long)r.Rsi, t.c_str());
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static PVOID g_onException = nullptr;

static uintptr_t Rel(uintptr_t at, int disp, int len) { int32_t r = 0; return at && mem::ReadRaw(at + disp, &r, 4) ? at + len + r : 0; }
static bool Is(uintptr_t at, std::initializer_list<int> want) { size_t i = 0; for (int w : want) { uint8_t b; if (!mem::Read(at + i++, b) || b != w) return false; } return true; }

bool InstallHooks() {
    if (!gin::Available() || !script::Ready() || !script::Native(kBuildMenu)) { Log("replay: no input or scripts - takeover is off"); return false; }
    enum { Sync, Check, Save, Picture, Confirm, Restore, Forget, StartSaving, Info, InfoKey, IsPlaying, Objects, Moved, Change, Count };
    static const struct { const char* name; const char* sig; } t[Count] = {
        {"sync", "48 89 5C 24 18 55 56 57 48 83 EC 30 83 B9 0C 01 00 00 00"},
        {"check", "40 57 48 83 EC 40 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 58 48 89 6C 24 60 48 89 74 24 68 41 8B F1"},
        {"save", "48 8B C4 55 41 54 41 55 41 56 41 57 48 8D 6C 24 A0 48 81 EC 60 01 00 00 48 C7 44 24 58 FE FF FF FF"},
        {"picture", "40 57 48 83 EC 50 48 8B F9 48 8B 0D ? ? ? ?"},
        {"confirm", "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 E8 ? ? ? ? 83 7B 18 FF"},
        {"restore", "48 89 5C 24 08 57 48 83 EC 20 83 B9 B8 00 00 00 00 8B FA"},
        {"forget", "40 55 53 56 57 41 54 41 55 41 56 41 57 48 8D 6C 24 C8 48 81 EC 38 01 00 00 48 C7 45 A0 FE FF FF FF"},
        {"start saving", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 E8 ? ? ? ? 48 8B C8"},
        {"info line", "40 57 48 83 EC 50 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 60 8B FA 48 8B 05 ? ? ? ?"},
        {"info key", "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 45 33 C0 48 8D 4C 24 40"},
        {"is playing", "40 57 48 83 EC 30 48 C7 44 24 20 FE FF FF FF 48 89 5C 24 48 48 8D 3D ? ? ? ? 48 89 7C 24 40 48 8B CF FF 15 ? ? ? ? 90 48 8B 0D ? ? ? ? 48 85 C9 74 11 48 8B 01 FF 50 68"},
        {"objects", "44 3B F2 7D 14 41 8B CE 48 03 C9 48 8B 05 ? ? ? ? 48 8B 0C C8 0F 18 09 8B CE 48 03 C9 48 8B 05 ? ? ? ? 48 8B 3C C8 48 85 FF"},   // in the collector of unused objects
        {"moved", "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 40 8B 81 90 00 00 00"},
        {"stage change", "48 8B C4 41 54 41 56 41 57 48 81 EC 20 01 00 00 48 C7 80 60 FF FF FF FE FF FF FF 48 89 58 08 48 89 68 10 48 89 70 18 48 89 78 20 0F 29 70 D8 0F 29 78 C8 4D 8B F1"}};
    uintptr_t at[Count];
    for (int i = 0; i < Count; ++i) {
        at[i] = mem::FindPattern(t[i].sig);
        if (!at[i]) { Log("replay: '%s' not found - takeover is off (another game version?)", t[i].name); return false; }
    }
    if (Is(at[IsPlaying] + 0x2A, {0x48, 0x8B, 0x0D})) g_curAt = Rel(at[IsPlaying] + 0x2A, 3, 7);
    if (Is(at[Picture] + 0x1C0, {0x48, 0x8B, 0x0D}) && Is(at[Picture] + 0x1D0, {0x48, 0x8B, 0x05}) && Rel(at[Picture] + 0x1C0, 3, 7) == Rel(at[Picture] + 0x1D0, 3, 7)) g_saverAt = Rel(at[Picture] + 0x1C0, 3, 7);
    if (Is(at[Picture] + 0x407, {0x89, 0x1D})) g_extraAt = Rel(at[Picture] + 0x407, 2, 6);
    const uintptr_t infoText = Is(at[Info] + 0xC6, {0xE8}) ? Rel(at[Info] + 0xC6, 1, 5) : 0;
    g_objectsAt = Rel(at[Objects] + 0xB, 3, 7);
    if (!g_curAt || !g_saverAt || !infoText) { Log("replay: layout not as expected - takeover is off"); return false; }
    if (const uintptr_t f = mem::FindPattern("48 89 5C 24 08 57 48 83 EC 30 48 8D 0D ? ? ? ? E8 ? ? ? ? 8B D8 33 FF 48 8B 05 ? ? ? ? D1 EB")) {
        g_random = (uint8_t*)Rel(f + 0xA, 3, 7); f_Draw = (uint32_t (*)(uint8_t*))Rel(f + 0x11, 1, 5);
    } else Log("replay: the random numbers were not found - a replay may stop some time after a takeover");
    f_World = (uintptr_t (*)())mem::FindPattern("48 8B 0D ? ? ? ? 48 8B 01 48 FF A0 A0 01 00 00");
    if (!f_World) Log("replay: the world's clocks were not found - a move can end a hair beside where it did after going back");
    uintptr_t copyTalk = 0;
    if (const uintptr_t f = mem::FindPattern("48 8B 2D ? ? ? ? 4C 8B 35 ? ? ? ? 0F 1F 44 00 00 3B F5 0F 84")) {      // the choice of a line, 7CD1C0
        spoken::Game g;
        const uintptr_t set = f - 0xDD;                     // it begins by setting how long both are to 0
        if (Is(set, {0xC7, 0x05}) && Is(set + 0x14, {0x89, 0x15}) && Is(f + 0x1C8, {0xE8})) {
            g.table = (spoken::Table*)Rel(f + 7, 3, 7);
            g.picked = (uint8_t*)g.table + 0x20;
            g.until = (uint8_t*)Rel(set, 2, 10) - 4;
            g.who = (uint8_t*)Rel(set + 0x14, 2, 6) - 4;
            copyTalk = Rel(f + 0x1C8, 1, 5);
            g.copy = [](void* to, const void* from) { o_CopyTalk(to, from); };
            g_talk.Set(g);
        }
    }
    uintptr_t tickEnd = 0;
    if (const uintptr_t f = mem::FindPattern("8B 7C 24 48 8B 74 24 4C 3B FE")) if (Is(f - 0x1C, {0xE8})) { tickEnd = Rel(f - 0x1C, 1, 5); g_tickEnd = f - 0x17; }
    if (!tickEnd) Log("replay: the loop of a picture was not found - a replay can go differently after fast forward into a super");
    if (!g_talk.Ready()) Log("replay: the lines of the fighters were not found - after a clash a replay can go differently when it was gone back over");
    g_canScrub = ring::Init(at[Save]) && ring::HookPlaces(g_saverAt);
    if (!g_canScrub) Log("replay: the list of saves is not as expected - no rewind");
    f_Moved = (void (*)(uint8_t*, int))at[Moved];
    f_Restore = (RestoreFn)at[Restore]; f_Forget = (ForgetFn)at[Forget]; f_StartSaving = (StartSavingFn)at[StartSaving];
    const struct { uintptr_t at; void* to; void** orig; } h[] = {
        {at[Sync], (void*)h_Sync, (void**)&o_Sync}, {at[Check], (void*)h_Check, (void**)&o_Check}, {at[Save], (void*)h_Save, (void**)&o_Save}, {at[Picture], (void*)h_Picture, (void**)&o_Picture},
        {at[Confirm], (void*)h_Confirm, (void**)&o_Confirm}, {at[Info], (void*)h_Info, (void**)&o_Info}, {infoText, (void*)h_InfoText, (void**)&o_InfoText}, {at[InfoKey], (void*)h_InfoKey, (void**)&o_InfoKey},
        {at[Change], (void*)h_StageChange, (void**)&o_StageChange}, {script::Native(kBuildMenu), (void*)h_BuildMenu, (void**)&o_BuildMenu}};
    for (auto& x : h) if (MH_CreateHook((void*)x.at, x.to, x.orig) != MH_OK) { Log("replay: hook at rva %llX failed - takeover is off", (unsigned long long)(x.at - mem::ModuleBase())); return false; }
    if (copyTalk && MH_CreateHook((void*)copyTalk, (void*)h_CopyTalk, (void**)&o_CopyTalk) == MH_OK) MH_EnableHook((void*)copyTalk);
    else if (copyTalk) o_CopyTalk = (void* (*)(void*, const void*))copyTalk;
    if (tickEnd && MH_CreateHook((void*)tickEnd, (void*)h_TickEnd, (void**)&o_TickEnd) == MH_OK) MH_EnableHook((void*)tickEnd);
    if (g_cfg.testCommands) g_onException = AddVectoredExceptionHandler(1, OnException);
    g_ready = true;
    for (auto& x : h) MH_EnableHook((void*)x.at);
    Log("replay: ready (playback pointer at rva %llX, saver at %llX)", (unsigned long long)(g_curAt - mem::ModuleBase()), (unsigned long long)(g_saverAt - mem::ModuleBase()));
    return true;
}
void Shutdown() {
    if (!g_ready) return;
    g_down = true;
    if (g_taken) { g_ask = (int)Ask::End; for (int i = 0; i < 50 && g_taken; ++i) Sleep(10); }
    for (int i = 0; i < 50 && ring::Grown(); ++i) Sleep(10);     // the next picture gives the game its own list back
    if (g_onException) RemoveVectoredExceptionHandler(g_onException);
    g_onException = nullptr;
}

}
