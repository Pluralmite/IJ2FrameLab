// IJ2FrameLab - see dummyrec.h
#include "quickload.h"
#include "resetkeys.h"
#include "dummyrec.h"
#include "buffer.h"
#include "aioptions.h"
#include "game.h"
#include "gameinput.h"
#include "hittext.h"
#include "hudmodel.h"
#include "ij2.h"
#include "memory.h"
#include "revnorm.h"
#include "config.h"
#include "log.h"
#include "MinHook.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <sstream>
#include <windows.h>

namespace drec {
using namespace rmix;

// ---- layout (Injustice2.exe, Dec 2026 Steam build) ---------------------------------------------------------------
// Controller record (12 of them, 0-7 real pads, 8-11 virtual): +08 owner PlayerInfo, +18 flags, +1C buttons held now,
// +2C buttons held last tick. Once per tick, before the simulation, the game polls the pads into +1C / +2C and then calls
// PadUpdate, which turns the difference into presses. PlayerInfo: +30 its controller record.
// GPracticeInfo (revn::PracticeInfo): block i (+48 + i * 40) drives the opponent of player i; +4 of it = ENEMY TYPE:
// 0 practice AI, 1 AI, 2 human, 3 record, 4 playback.
static const uintptr_t kCtrl = 0x30, kFlags = 0x18, kNow = 0x1C, kLast = 0x2C;
static const uintptr_t kState = 0xA34, kFacing = 0xCE4, kFrame = 0xA0;
static const uintptr_t kInputOptions = 0x39C;   // PlayerInfo: that player's control options, e.g. whether short motions count
struct InputOptions { uint32_t v[7]; };
static const uint32_t kNotOurs = 0x2008;   // an AI has taken the record over again

typedef void (*PadUpdateFn)();
typedef void (*InfoFn)(uintptr_t info);
typedef void (*ApplyFn)(uintptr_t gpi, int block);
typedef uintptr_t (*FreeFn)();
typedef int (*BindFn)(uintptr_t info, uintptr_t ctrl);
typedef uintptr_t (*MakeDroneFn)(uintptr_t info);                                  // returns its brain
typedef void (*LoadScriptFn)(uintptr_t brain, const char* script, int);
typedef void (*EnterFn)(uintptr_t ctrl, uint32_t button, int time, uint32_t held);
static PadUpdateFn o_PadUpdate = nullptr;
static struct {
    uintptr_t padUpdate, applyEnemyType, releasePad, droneToPlayer, clearPresses, enterPress, freeController, bindController, engine, makeDrone, loadScript, practiceAi;
} g_fn{};
static bool g_ready = false;

static std::mutex g_mtx;                   // everything below
struct Rec { Words words; bool mix = true; Chance chance = Chance::Normal; std::string label; };
using Set = std::map<int, Rec>;            // slot -> recording
static std::map<std::string, Set> g_sets;  // dummy character -> its slots
static std::vector<std::string> g_other;   // lines of the file that are not ours to understand: kept as they are
static bool g_loaded = false;
static std::string g_who[2];
static Options g_opt;
static bool g_allowed = false, g_down = false, g_idle = true;
static int g_wantRec = -1, g_wantPlay = -1;
static bool g_wantUnpause = false;
static bool g_on = false;                  // random playback is running
static Reveal g_played;                    // ... and what it played
static bool g_pressRec = false, g_pressPlay = false;   // asked for by a key, the menu or a script
static bool g_dbg = false;
static bool g_dbgFlags = false;   // test switch: every change of both fighters' state flags
static std::string g_msg;                  // View::Kind::Note
static ULONGLONG g_msgUntil = 0;
static int g_saved = -1;                   // View::Kind::Saved
static ULONGLONG g_savedUntil = 0;

enum class Mode { None, Record, Play };
static struct {
    Mode mode = Mode::None;
    int slot = 0;
    int run = 0;                   // counts recordings and playbacks
    int dummy = 1;                 // which player
    uintptr_t info = 0, ctrl = 0;  // the dummy's, while we hold it
    bool own = false;              // ctrl is a virtual one we bound (false: the pad of a human second player)
    InputOptions options{};        // the dummy's own control options; while we hold it, it has the user's
    bool haveOptions = false;
    uint32_t fed = 0;              // what the dummy "holds"
    uint32_t frame = 0;            // simulation frame of the last feed
    bool first = false;
    Words words;
    int idx = 0;
    bool drain = false;            // the user's pad stays silent until it has been let go
    int unpause = -1;
    int settle = 0;
    int pressBack = 0;             // ticks BACK is still pressed for the user
    int back = 1000;               // frames since BACK (POSITION RESET) was let go
    bool recHeld = false, playHeld = false;
    int waitSlot = -1;             // wake-up pick that starts with a plain attack: held back until presses count
} S;
static Recorder g_rec;
static DummyState g_ds;
static Dummy g_now = Dummy::Free;
static Director g_dir((uint32_t)GetTickCount64() ^ 0x9E3779B9u);

// what the dummy was seen doing while it was recorded (render thread, from the frame meter); also while a recording is played
// that is only named after its inputs (made with the first version)
static struct {
    bool on = false, play = false;
    int run = 0;                   // S.run it belongs to
    std::string who;
    int slot = 0;
    uint64_t base = 0;             // meter frame of the recording's first frame
    int length = 0;                // 0 = still recording
    std::map<uint32_t, std::string> moves;   // first frame -> name
} g_see;

static uint32_t R32(uintptr_t a) { return mem::ReadOr<uint32_t>(a, 0); }
static uintptr_t R64(uintptr_t a) { return mem::ReadOr<uintptr_t>(a, 0); }
static void W32(uintptr_t a, uint32_t v) { mem::Write(a, v); }
static bool InModule(uintptr_t a) { return a > mem::ModuleBase() && a < mem::ModuleBase() + mem::ModuleSize(); }

// ---- storage -------------------------------------------------------------------------------------------------------
static std::string FilePath() { return g_cfg.dir + "IJ2FrameLab_recordings.txt"; }
static void Load() {
    g_loaded = true;
    FILE* f = fopen(FilePath().c_str(), "rb");
    if (!f) return;
    std::string all;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && all.size() < (8u << 20)) all.append(buf, n);
    fclose(f);
    std::stringstream ss(all);
    std::string line;
    int ok = 0;
    while (std::getline(ss, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        Stored s;
        if (ParseLine(line, s)) { Rec& r = g_sets[s.who][s.slot]; r.words = std::move(s.words); r.mix = s.mix; r.chance = s.chance; r.label = s.label.empty() ? Describe(r.words, {}) : s.label; ++ok; }
        else g_other.push_back(line);
    }
    Log("drec: %d recordings read%s", ok, g_other.empty() ? "" : (", " + std::to_string(g_other.size()) + " lines not understood (kept)").c_str());
}
static void Save() {
    const std::string path = FilePath(), tmp = path + ".tmp";
    FILE* f = fopen(tmp.c_str(), "wb");
    if (!f) { Log("drec: cannot write %s", tmp.c_str()); return; }
    fputs("; IJ2 Frame Lab - dummy recordings: character, slot (0-5), 1 PLAY / 0 OFF (+2 RARE, +4 OFTEN), =what it does, then buttons*frames\r\n", f);
    for (auto& c : g_sets)
        for (auto& r : c.second) {
            Stored s; s.who = c.first; s.slot = r.first; s.mix = r.second.mix; s.chance = r.second.chance; s.label = r.second.label; s.words = r.second.words;
            fputs((FormatLine(s) + "\r\n").c_str(), f);
        }
    for (auto& l : g_other) fputs((l + "\r\n").c_str(), f);
    const bool ok = fflush(f) == 0 && !ferror(f);
    fclose(f);
    if (!ok || !MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) Log("drec: saving the recordings failed (%lu)", GetLastError());
}
static const std::string& Who() { static const std::string none = "unknown"; const std::string& w = g_who[S.dummy]; return w.empty() ? none : w; }
static Rec* Find(int slot) {
    auto c = g_sets.find(Who());
    if (c == g_sets.end()) return nullptr;
    auto r = c->second.find(slot);
    return r == c->second.end() || r->second.words.empty() ? nullptr : &r->second;
}

static void Say(const std::string& s, int ms) { g_msg = s; g_msgUntil = GetTickCount64() + ms; g_savedUntil = 0; }
static const char* KeyName(Btn b, const char* keyboard) {
    static const char* const n[] = {"L3", "R3", "RS UP", "RS DOWN", "RS LEFT", "RS RIGHT"};
    return b < Btn::Off && gin::Current() != glyph::Family::Keyboard ? n[(int)b] : keyboard;
}

// ---- taking the dummy over and giving it back (game thread) --------------------------------------------------------
static int EnemyType(uintptr_t gpi, int block) { return (int)mem::ReadOr<int8_t>(gpi + 0x4C + block * 0x40, 0); }

static bool Take(uintptr_t gpi) {
    const int type = EnemyType(gpi, 1 - S.dummy);
    if (type == 3 || type == 4) {
        Log("drec: ENEMY TYPE is RECORD / PLAYBACK - not touching the dummy");
        Say("SET ENEMY TYPE TO CUSTOM IN AI OPTIONS FIRST", 4000);
        g_on = false;
        return false;
    }
    const uintptr_t info = ij2::GetInfo(S.dummy);
    if (!mem::LooksLikePointer(info)) return false;
    uintptr_t c = R64(info + kCtrl);
    S.info = info; S.fed = 0; S.first = true;
    if (type == 2 && InModule(c)) { S.ctrl = c; S.own = false; }   // a human second player: speak over their pad
    else {
        ((InfoFn)g_fn.releasePad)(info);
        ((InfoFn)g_fn.droneToPlayer)(info);
        c = ((FreeFn)g_fn.freeController)();
        if (!InModule(c) || !((BindFn)g_fn.bindController)(info, c) || R64(info + kCtrl) != c) {
            Log("drec: no free controller for the dummy (%llX)", (unsigned long long)c);
            ((ApplyFn)g_fn.applyEnemyType)(gpi, 1 - S.dummy);
            S.info = 0;
            return false;
        }
        W32(c + kFlags, R32(c + kFlags) | 0x400);   // "fed by a recording", as the game marks its own
        S.ctrl = c; S.own = true;
    }
    W32(c + kNow, 0); W32(c + kLast, 0);
    ((InfoFn)g_fn.clearPresses)(c);
    // special moves must come out of the same inputs as for the user (the AI's options only take full motions)
    InputOptions user;
    S.haveOptions = mem::Read(info + kInputOptions, S.options) && mem::Read(ij2::GetInfo(1 - S.dummy) + kInputOptions, user) && mem::Write(info + kInputOptions, user);
    if (g_dbg) Log("drec: took P%d (enemy type %d, controller %d, flags %X)", S.dummy + 1, type, (int)R32(c), R32(c + kFlags));
    return true;
}
static bool StillHeld() {
    return S.info && S.info == ij2::GetInfo(S.dummy) && R64(S.info + kCtrl) == S.ctrl && (!S.own || !(R32(S.ctrl + kFlags) & kNotOurs));
}
// ai: the dummy goes back to what AI OPTIONS says (false when the fight itself is going away)
static void GiveBack(uintptr_t gpi, bool ai) {
    if (!S.info) return;
    if (S.haveOptions && S.info == ij2::GetInfo(S.dummy)) mem::Write(S.info + kInputOptions, S.options);
    S.haveOptions = false;
    if (StillHeld()) {
        W32(S.ctrl + kNow, 0); W32(S.ctrl + kLast, 0);
        ((InfoFn)g_fn.clearPresses)(S.ctrl);
        if (S.own) {
            ((InfoFn)g_fn.releasePad)(S.info);
            if (ai && gpi) ((ApplyFn)g_fn.applyEnemyType)(gpi, 1 - S.dummy);
        }
        if (g_dbg) Log("drec: gave P%d back (%s)", S.dummy + 1, ai ? "AI" : "fight over");
    } else Log("drec: P%d had already been taken over by the game", S.dummy + 1);
    S.info = S.ctrl = 0;
    S.fed = 0;
}
static void Feed(uint32_t w, bool advanced) {
    W32(S.ctrl + kLast, advanced ? S.fed : w);   // a tick without a simulated frame must not repeat the press
    W32(S.ctrl + kNow, w);
    S.fed = w;
}

// ---- while the user's controller moves the dummy, his own fighter is played by the game's practice AI. That one always reads the user's
// AI OPTIONS, whoever it plays: BLOCK MODE, MOVEMENT MODE, the escapes and so on count for the fighter that is being hit. REVERSAL and WAKEUP
// ATTACK are lists of the dummy's own moves, which the other fighter does not have: they are off meanwhile.
static struct { uintptr_t info = 0, pad = 0; InputOptions options; uintptr_t mode[2] = {}; int8_t was[2] = {}; } g_mate;
static void MateTake(uintptr_t gpi) {
    const int user = 1 - S.dummy;
    const uintptr_t info = ij2::GetInfo(user), pad = info ? R64(info + kCtrl) : 0;
    if (g_mate.info || !g_fn.makeDrone || !S.own || !InModule(pad) || R32(pad) > 7 || !mem::Read(info + kInputOptions, g_mate.options)) return;
    for (int i = 0; i < 2; ++i) {
        g_mate.mode[i] = gpi + 0x48 + user * 0x40 + (i ? 0x0E : 0x0C);
        g_mate.was[i] = mem::ReadOr<int8_t>(g_mate.mode[i], 0);
        if (g_mate.was[i]) mem::Write(g_mate.mode[i], (int8_t)0);
    }
    g_mate.info = info; g_mate.pad = pad;
    W32(pad + kNow, 0); W32(pad + kLast, 0);
    ((InfoFn)g_fn.releasePad)(info);           // what the game does for ENEMY TYPE: CUSTOM, on the other side
    const uintptr_t brain = ((MakeDroneFn)g_fn.makeDrone)(info);
    if (brain) ((LoadScriptFn)g_fn.loadScript)(brain, (const char*)g_fn.practiceAi, 0);
    const uintptr_t c = R64(info + kCtrl);
    if (InModule(c) && c != pad) { W32(c + kNow, 0); W32(c + kLast, 0); ((InfoFn)g_fn.clearPresses)(c); }
    Log("drec: P%d is played by the practice AI meanwhile (brain %llX, controller %d, pad %d)", user + 1, (unsigned long long)brain, InModule(c) ? (int)R32(c) : -1, (int)R32(pad));
}
static void MateGive() {
    if (!g_mate.info) return;
    const uintptr_t info = g_mate.info, pad = g_mate.pad;
    for (int i = 0; i < 2; ++i) if (g_mate.was[i] && mem::ReadOr<int8_t>(g_mate.mode[i], -1) == 0) mem::Write(g_mate.mode[i], g_mate.was[i]);
    g_mate.info = g_mate.pad = 0;
    if (!ij2::GameInfo() || (ij2::GetInfo(0) != info && ij2::GetInfo(1) != info)) { Log("drec: the fight is gone, nothing to give back to the user"); return; }
    if (R64(info + kCtrl) != pad) {
        ((InfoFn)g_fn.releasePad)(info);
        ((InfoFn)g_fn.droneToPlayer)(info);
        ((BindFn)g_fn.bindController)(info, pad);
    }
    mem::Write(info + kInputOptions, g_mate.options);
    W32(pad + kNow, 0); W32(pad + kLast, 0);
    ((InfoFn)g_fn.clearPresses)(pad);
    Log("drec: the user has his fighter back (%s, pad %d)", R64(info + kCtrl) == pad ? "ok" : "FAILED", (int)R32(pad));
}

static ResetAfter g_reset;                   // RESET BETWEEN RECORDINGS
static Tail g_tail;                          // keeps the dummy until its last move is over
static void Stop(uintptr_t gpi, const char* why) {
    if (S.mode == Mode::None) return;
    Log("drec: slot %d %s (%s) after %d of %d frames", S.slot + 1, S.mode == Mode::Play ? "stopped" : "recording ended", why, S.mode == Mode::Play ? S.idx : (int)g_rec.Data().size(),
        (int)S.words.size());
    if (S.mode == Mode::Play && g_on) g_played.Ended(S.slot);
    if (S.mode == Mode::Play && g_see.play && strcmp(why, "done")) g_see.on = false;   // cut short: says nothing about the whole
    if (S.mode == Mode::Play && g_on && (!strcmp(why, "done") || !strcmp(why, "hit"))) g_reset.Ended(); else g_reset.Forget();
    GiveBack(gpi, true);
    MateGive();
    S.mode = Mode::None;
    g_dir.Ended();
}

// ---- BLOCK MODE: AFTER BLOCK needs a dummy that blocks, AFTER HIT one that does not always block. While random playback
// runs the game's own setting is changed for that, and put back afterwards unless the user has changed it meanwhile.
static struct { int want = 0, old = -1, ours = 0; uintptr_t at = 0; } g_block;   // want: 0 leave it, 1 always, 2 not always
static void BlockMode(uintptr_t gpi, int want) {
    if (want == g_block.want || !gpi) return;
    g_block.want = want;
    if (g_block.old >= 0 && mem::ReadOr<int8_t>(g_block.at, -1) == g_block.ours) mem::Write(g_block.at, (int8_t)g_block.old);
    g_block.old = -1;
    if (!want) return;
    g_block.at = gpi + 0x48 + (1 - S.dummy) * 0x40 + 6;
    const int cur = mem::ReadOr<int8_t>(g_block.at, -1);
    if (cur < 0 || (cur == 3) == (want == 1)) return;
    g_block.old = cur; g_block.ours = want == 1 ? 3 : 0;
    mem::Write(g_block.at, (int8_t)g_block.ours);
    Log("drec: BLOCK MODE %d -> %d while random playback runs", cur, g_block.ours);
}
static int Ready() {
    int n = 0;
    for (int i = 0; i < kSlots; ++i) { Rec* r = Find(i); n += r && r->mix; }
    return n;
}

// ---- the recording is over
static void EndRecording(uintptr_t gpi, Recorder::Result r) {
    if (r == Recorder::Result::Saved && !g_rec.Data().empty()) {
        Rec& to = g_sets[Who()][S.slot];
        to.words = g_rec.Data(); to.mix = true;
        to.label = Describe(to.words, {});   // until the frame meter has seen the last move (Tick)
        Save();
        g_msgUntil = 0; g_saved = S.slot; g_savedUntil = GetTickCount64() + 3500;
        if (g_see.on && !g_see.play) g_see.length = (int)to.words.size();
        Stop(gpi, "saved");
    } else {
        g_see.on = false;
        Say("RECORDING CANCELLED", 2000);
        Stop(gpi, "cancelled");
    }
}

// ---- the two buttons
static PadState Now() {
    PadState p;
    p.on = g_on; p.playing = S.mode == Mode::Play; p.armed = S.mode == Mode::Record && g_rec.GetState() != Recorder::State::Recording;
    p.recording = S.mode == Mode::Record && !p.armed; p.ready = Ready();
    for (int i = kSlots - 1; i >= 0; --i) if (!Find(i)) p.firstEmpty = i;
    return p;
}
static void RandomStart() { g_on = true; g_played.Clear(); g_msgUntil = g_savedUntil = 0; g_dir.Ended(); g_reset.Forget(); S.waitSlot = -1; Log("drec: random playback on"); }
static void RandomStop(const char* why) { if (g_on) Log("drec: random playback off (%s)", why); g_on = false; S.waitSlot = -1; g_reset.Forget(); S.pressBack = 0; }
// after the fight was loaded again from the pause menu: ENEMY TYPE and random playback as they were
static struct { int ticks = 0, type = 0; bool random = false; } g_after;
static void AfterLoad(uintptr_t gpi) {
    if (g_after.ticks <= 0 || --g_after.ticks > 0 || S.mode != Mode::None) return;
    const int block = 1 - S.dummy;
    if (g_after.type != EnemyType(gpi, block) && g_after.type >= 0 && g_after.type <= 2) {   // not the game's own RECORD / PLAYBACK: what it had recorded is gone
        mem::Write<uint8_t>(gpi + 0x4C + block * 0x40, (uint8_t)g_after.type);
        ((ApplyFn)g_fn.applyEnemyType)(gpi, block);
        Log("drec: ENEMY TYPE is %d again", g_after.type);
    }
    if (g_after.random && !g_on) RandomStart();
}
static void DoRecord(uintptr_t gpi) {
    const PadState p = Now();
    switch (PressRecord(p)) {
    case Act::End: EndRecording(gpi, g_rec.Finish()); break;
    case Act::Full: Say("ALL 6 SLOTS ARE FULL - DELETE ONE IN AI OPTIONS", 3500); break;
    case Act::Record: RandomStop("recording"); if (S.mode == Mode::Play) Stop(gpi, "recording"); g_wantRec = p.firstEmpty; g_wantPlay = -1; break;
    default: break;
    }
}
static void SayEmpty() {
    bool any = false;
    for (int i = 0; i < kSlots; ++i) any = any || Find(i);
    Say(any ? "ALL SLOTS ARE SET TO OFF IN AI OPTIONS" : std::string("NOTHING RECORDED YET - ") + KeyName(g_opt.rec, "F9") + " RECORDS", 3000);
}
static void DoPlay(uintptr_t gpi) {
    const Act a = PressPlay(Now());
    if (a == Act::End || a == Act::EndAndPlay) EndRecording(gpi, g_rec.Finish());
    if (a == Act::Play || (a == Act::EndAndPlay && Ready())) RandomStart();
    if (a == Act::Stop) { RandomStop("button"); g_wantPlay = -1; if (S.mode == Mode::Play) Stop(gpi, "button"); Say("RANDOM PLAYBACK STOPPED", 1500); }
    if (a == Act::Empty) SayEmpty();
}
static bool Held(Btn b, uint32_t word, uint8_t rs) {
    if (b == Btn::L3) return word & 0x400;
    if (b == Btn::R3) return word & 0x800;
    return b < Btn::Off && (rs & (1 << ((int)b - (int)Btn::RsUp)));
}

static bool Start(uintptr_t gpi, int slot, bool tight) {
    Rec* r = Find(slot);
    if (!r || !Take(gpi)) return false;
    S.mode = Mode::Play; ++S.run; S.slot = slot; S.words = r->words; S.idx = 0; g_played.Started();
    if (tight) {   // the directions of the first motion are entered now, dated before this frame
        const bool facing = R32(ij2::GetObj(S.dummy) + kFacing) != 0;
        const int now = (int)R32(R64(g_fn.engine) + kFrame);
        for (auto& p : LeadPresses(S.words)) {
            uint32_t d = facing ? p.dir : Dir8(Mirror(Plain(p.dir)));
            ((EnterFn)g_fn.enterPress)(S.ctrl, d, now - p.before, d);
        }
        S.idx = LeadIn(S.words);
        if (S.idx) { uint32_t h = S.words[S.idx - 1]; S.fed = facing ? h : Mirror(h); }
    }
    if (g_cfg.verboseLog) Log("drec: playing slot %d (%d frames%s)", slot + 1, (int)S.words.size(), S.idx ? ", motion entered at once" : "");
    return true;
}

// A plain attack is ignored during the first part of the get-up; a motion (special move) is not, and held directions
// should count as early as possible.
static bool NeedsFreeFrame(const Words& w) {
    if (w.empty()) return false;
    if (w[0] & ~kDirs) return true;
    return LeadIn(w) > 0 && LeadPresses(w).size() < 2;
}

// ---- once per tick, before the game reads the controllers ----------------------------------------------------------
static void BeforePads() {
    std::lock_guard<std::mutex> l(g_mtx);
    const uintptr_t gi = ij2::GameInfo();
    const uintptr_t gpi = g_allowed || S.mode != Mode::None || g_block.want ? revn::PracticeInfo() : 0;   // looked up by Tick before it allows anything
    if (g_down || !g_allowed || !gi || !gpi) {
        if (S.mode != Mode::None) { GiveBack(gpi, g_allowed && gi); S.mode = Mode::None; }
        MateGive();
        BlockMode(gpi, 0);
        RandomStop("no practice fight");
        g_rec.Abort(); g_see.on = false;
        g_pressRec = g_pressPlay = false;
        S.drain = false; S.unpause = -1; S.waitSlot = -1;
        g_wantRec = g_wantPlay = -1; g_wantUnpause = false;
        g_idle = true;
        return;
    }
    if (S.mode == Mode::None) S.dummy = mem::ReadOr<uint8_t>(gpi + 0x8C, 0) == 2 ? 1 : 0;
    const uintptr_t human = ij2::GetInfo(1 - S.dummy);
    const uintptr_t hc = g_mate.info ? g_mate.pad : human ? R64(human + kCtrl) : 0;   // the user's controller
    const bool haveHc = InModule(hc);
    auto silence = [&]() { if (haveHc) { W32(hc + kNow, 0); W32(hc + kLast, 0); } };

    AfterLoad(gpi);

    const uint32_t word = haveHc ? R32(hc + kNow) : 0;
    const uint8_t rs = ibuf::RealRightStick();
    const bool recHeld = Held(g_opt.rec, word, rs), playHeld = Held(g_opt.play, word, rs);
    const bool recEdge = recHeld && !S.recHeld, playEdge = playHeld && !S.playHeld;
    S.recHeld = recHeld; S.playHeld = playHeld;

    if (g_dbg && haveHc) { static uint32_t was = 0; const uint32_t h = R32(hc + kNow); if (h != was) { was = h; Log("drec: P%d holds %X", 2 - S.dummy, h); } }
    if (ij2::GamePaused()) {
        if (g_wantUnpause && haveHc) {   // press START for the user, for one tick
            g_wantUnpause = false;
            S.unpause = 0;
        }
        if (S.unpause >= 0 && haveHc) {
            W32(hc + kLast, 0); W32(hc + kNow, S.unpause % 30 == 10 ? kStart : 0);
            if (++S.unpause > 240) { S.unpause = -1; Log("drec: the pause menu did not close"); g_wantRec = g_wantPlay = -1; g_pressRec = g_pressPlay = false; }
        }
        if (S.mode != Mode::None && StillHeld()) { W32(S.ctrl + kNow, 0); W32(S.ctrl + kLast, 0); }   // S.fed is kept for when it goes on
        if (S.unpause < 0 && !g_wantUnpause) g_pressRec = g_pressPlay = false;   // F9 / F10 in the pause menu
        BlockMode(gpi, 0);   // AI OPTIONS shows the user's own setting
        return;
    }
    if (S.unpause >= 0) { S.unpause = -1; S.drain = true; S.settle = 0; }
    g_wantUnpause = false;

    const uint32_t frame = R32(gi + kFrame);
    const bool adv = frame != S.frame;
    S.frame = frame;
    const uintptr_t obj = ij2::GetObj(S.dummy);
    if (!obj) return;
    const uint32_t flags = R32(obj + kState);
    const bool facing = R32(obj + kFacing) != 0;
    if (adv) { g_now = g_ds.Step(flags); if (S.settle < 1000) ++S.settle; if (S.mode == Mode::None) g_played.Step(g_now); }
    if (adv && g_dbgFlags) {
        static uint32_t was[2]; static int len[2];
        for (int i = 0; i < 2; ++i) {
            const uintptr_t o = ij2::GetObj(i);
            const uint32_t f = o ? R32(o + kState) : 0;
            if (f == was[i]) { ++len[i]; continue; }
            Log("pflags: P%d %X for %d", i + 1, was[i], len[i]);
            was[i] = f; len[i] = 1;
        }
    }
    uint32_t held = haveHc ? R32(hc + kNow) : 0;
    {   // the stick clicks we use are not for the game
        uint32_t mine = 0;
        for (Btn b : {g_opt.rec, g_opt.play}) mine |= b == Btn::L3 ? 0x400 : b == Btn::R3 ? 0x800 : 0;
        if (haveHc && ((held | R32(hc + kLast)) & mine)) { W32(hc + kNow, held & ~mine); W32(hc + kLast, R32(hc + kLast) & ~mine); }
        held &= ~mine;
        S.back = held & kBack ? 0 : S.back < 1000 ? S.back + (adv ? 1 : 0) : S.back;
    }

    if (held & kBack) { g_reset.Forget(); S.pressBack = 0; }   // the user did it himself
    if (adv && S.mode == Mode::None && g_reset.Step(g_on && g_opt.reset, g_now)) { S.pressBack = 3; Log("drec: positions reset after slot %d", S.slot + 1); }
    if (S.mode != Mode::None && !StillHeld()) {
        GiveBack(gpi, true);
        MateGive();
        S.mode = Mode::None; g_rec.Abort(); g_see.on = false; g_dir.Ended();
    }
    if (recEdge || g_pressRec) DoRecord(gpi);
    else if (playEdge || g_pressPlay) DoPlay(gpi);
    g_pressRec = g_pressPlay = false;
    if (g_on && !Ready()) { RandomStop("nothing to play"); SayEmpty(); }
    BlockMode(gpi, !g_on ? 0 : g_opt.when == When::AfterBlock ? 1 : g_opt.when == When::AfterHit ? 2 : 0);
    if (S.pressBack > 0 && haveHc) {   // press BACK for the user: the game's own reset, with RESET POSITION and RESET DISTANCE of PRACTICE OPTIONS
        W32(hc + kNow, kBack); W32(hc + kLast, S.pressBack == 3 ? 0 : kBack);
        if (adv || S.pressBack == 3) --S.pressBack;
        S.back = 0;
        S.drain = false;
        g_idle = false;
        return;
    }

    if (S.mode == Mode::Record) {
        const bool tick = adv || S.first;
        S.first = false;
        Recorder::Result r = Recorder::Result::None;
        if (tick) r = g_rec.Step(held | (recHeld || playHeld ? kClicks : 0), facing);   // ours are not in `held`
        if (r != Recorder::Result::None) {
            EndRecording(gpi, r);
            S.drain = true;
        } else Feed(g_rec.GetState() == Recorder::State::Release ? 0 : Plain(held), tick);
        silence();
        if (S.drain && !held) S.drain = false;
        g_idle = S.mode == Mode::None && !g_block.want;
        return;
    }

    if (S.mode == Mode::Play) {
        const bool tick = adv || S.first;
        if (adv && !S.first && (g_now == Dummy::Hit || g_now == Dummy::Down)) Stop(gpi, "hit");
        else if (held & kBack) Stop(gpi, "position reset");
        else {
            const int n = (int)S.words.size();
            const bool step = adv && !S.first;
            S.first = false;
            if (step && S.idx < n && ++S.idx == n) g_tail.Start();
            else if (step && S.idx == n && g_tail.Step(g_now)) S.idx = n + 1;
            if (S.idx > n) Stop(gpi, "done");   // the AI is back
            else {
                uint32_t w = S.idx < n ? S.words[S.idx] : 0;
                Feed(facing ? w : Mirror(w), tick);
            }
        }
        if (g_dbg && adv) Log("drec: f%u idx %d fed %X flags %X facing %d state %d", frame, S.idx, S.fed, flags, (int)facing, (int)g_now);
    }

    if (S.drain) { if (held) silence(); else S.drain = false; }

    if (S.mode == Mode::None && adv) {
        if (g_wantRec >= 0) {
            const int slot = g_wantRec;
            g_wantRec = -1;
            RandomStop("recording");
            if (Take(gpi)) { S.mode = Mode::Record; ++S.run; S.slot = slot; S.words.clear(); MateTake(gpi); g_rec.Arm(); g_msgUntil = g_savedUntil = 0; Log("drec: recording slot %d for %s", slot + 1, Who().c_str()); }
        } else if (g_wantPlay >= 0) {
            if (g_now == Dummy::Free && S.settle >= 20) { const int slot = g_wantPlay; g_wantPlay = -1; Start(gpi, slot, false); }
        } else if (S.waitSlot >= 0) {
            const bool canPress = (g_now == Dummy::GetUp || g_now == Dummy::Free) && !(flags & 0x4000);
            if (g_now == Dummy::Hit || g_now == Dummy::Down || g_now == Dummy::Block) S.waitSlot = -1;
            else if (canPress) { const int slot = S.waitSlot; S.waitSlot = -1; Start(gpi, slot, true); }
        } else {
            Director::Cfg c;
            c.on = g_on && S.back >= 30 && !g_reset.Pending(); c.when = g_opt.when; c.gap = g_opt.gap;   // not while the positions are being reset
            for (int i = 0; i < kSlots; ++i) { Rec* r = Find(i); c.weight[i] = r && r->mix ? Weight(r->chance) : 0; }
            const int slot = g_dir.Step(c, g_now);
            if (slot >= 0) {
                if (c.when == When::WakeUp && (flags & 0x4000) && NeedsFreeFrame(Find(slot)->words)) S.waitSlot = slot;
                else Start(gpi, slot, c.when != When::Loop);
            }
        }
        // a start on this tick is fed on this tick
        if (S.mode == Mode::Play) {
            S.first = false;
            uint32_t w = S.words[S.idx];
            Feed(facing ? w : Mirror(w), true);
            if (g_dbg) Log("drec: f%u START idx %d fed %X flags %X facing %d", frame, S.idx, S.fed, flags, (int)facing);
        }
    }
    g_idle = S.mode == Mode::None && !g_block.want;
}

static void h_PadUpdate() {
    gin::GameThread();     // first: what the mod's own menus take must not reach anybody else
    BeforePads();
    hittext::GameThread();
    aiopt::GameThread(ij2::GamePaused());
    ql::GameThread();
    rkeys::GameThread();
    o_PadUpdate();
}

bool InstallHooks() {
    struct { const char* name; const char* sig; uintptr_t* to; } t[] = {
        {"pad update", "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8D 3D ? ? ? ? 33 F6 48 8D 2D ? ? ? ? 48 8B 0D ? ? ? ? 39 71 1C 75", &g_fn.padUpdate},
        {"apply enemy type", "48 89 5C 24 10 48 89 6C 24 18 57 48 83 EC 20 48 63 FA 48 8B E9 48 8B 0D ? ? ? ? 8B D7 E8 ? ? ? ? 48 8B C8 E8 ? ? ? ? 48 8B D8 48 85 C0 0F 84 ? ? ? ? 48 89 74 24 30 48 8B F7 48 C1 E6 06", &g_fn.applyEnemyType},
        {"release pad", "48 85 C9 74 2E 53 48 83 EC 20 48 8B 41 30 48 8B D9 48 85 C0 74 18 81 60 18 FF DF FF FF", &g_fn.releasePad},
        {"drone to player", "40 53 48 83 EC 20 48 8B 41 30 48 8B D9 48 85 C0 74 5F 81 60 18 F7 1F FE FF", &g_fn.droneToPlayer},
        {"clear presses", "48 8B D1 48 85 C9 0F 84 ? ? ? ? 48 63 01 83 F8 0C 0F 8D ? ? ? ? 48 69 C8 70 10 00 00", &g_fn.clearPresses},
        {"enter press", "48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 83 EC 20 48 83 79 08 00 41 8B F1 45 8B F0 8B FA 48 8B E9", &g_fn.enterPress},
        {"free controller", "B9 08 00 00 00 48 8D 15 ? ? ? ? 0F 1F 40 00 83 F9 0C 72 04 33 C0 EB 0C 8B C1 48 69 C0 B8 02 00 00", &g_fn.freeController},
        {"bind controller", "48 89 5C 24 08 57 48 83 EC 20 48 8B FA 48 8B D9 48 85 D2 74 60 48 85 C9 74 5B 48 8B 42 08", &g_fn.bindController},
    };
    for (auto& s : t) {
        *s.to = mem::FindPattern(s.sig);
        if (!*s.to) { Log("drec: '%s' not found - dummy recordings are off (another game version?)", s.name); return false; }
    }
    // making a fighter an AI: the calls of "apply enemy type" for ENEMY TYPE: CUSTOM
    {
        const uintptr_t f = g_fn.applyEnemyType;
        uint8_t c[3][7];
        int32_t to[3];
        if (mem::ReadRaw(f + 0xE2, c[0], 5) && c[0][0] == 0xE8 && mem::ReadRaw(f + 0xEF, c[1], 7) && c[1][0] == 0x48 && c[1][1] == 0x8D && c[1][2] == 0x15 && mem::ReadRaw(f + 0xF9, c[2], 5) && c[2][0] == 0xE8) {
            memcpy(&to[0], c[0] + 1, 4); memcpy(&to[1], c[1] + 3, 4); memcpy(&to[2], c[2] + 1, 4);
            const uintptr_t name = f + 0xEF + 7 + to[1];
            char n[16] = "";
            if (mem::ReadRaw(name, n, 15) && !strcmp(n, "AI_Practice.mko")) { g_fn.makeDrone = f + 0xE2 + 5 + to[0]; g_fn.loadScript = f + 0xF9 + 5 + to[2]; g_fn.practiceAi = name; }
        }
        if (!g_fn.makeDrone) Log("drec: the practice AI was not found - the user's fighter just stands while a recording is made");
    }
    // the engine clock the presses are dated with: mov rcx, [rip + x] at +4D of "enter press"
    uint8_t m[7];
    if (!mem::ReadRaw(g_fn.enterPress + 0x4D, m, 7) || m[0] != 0x48 || m[1] != 0x8B || m[2] != 0x0D) { Log("drec: engine clock not found - dummy recordings are off"); return false; }
    int32_t rel;
    memcpy(&rel, m + 3, 4);
    g_fn.engine = g_fn.enterPress + 0x4D + 7 + rel;
    if (MH_CreateHook((void*)g_fn.padUpdate, (void*)&h_PadUpdate, (void**)&o_PadUpdate) != MH_OK || MH_EnableHook((void*)g_fn.padUpdate) != MH_OK) {
        o_PadUpdate = nullptr;
        Log("drec: hook failed - dummy recordings are off");
        return false;
    }
    g_ready = true;
    int32_t base = 0;   // lea rdx, [the controller records] at +5 of "free controller"
    if (mem::Read(g_fn.freeController + 8, base)) gin::Init(g_fn.freeController + 12 + base);
    Log("drec: hook pad update at rva %llX", (unsigned long long)(g_fn.padUpdate - mem::ModuleBase()));
    return true;
}
bool Available() { return g_ready; }

// ---- render thread ---------------------------------------------------------------------------------------------------
// A recording is named after the moves the frame meter saw: during it, and shortly after its last input.
static void SeeMoves(const PlayerMeter& m, uint64_t frame) {
    const bool recording = S.mode == Mode::Record && g_rec.GetState() == Recorder::State::Recording;
    if (g_see.on && g_see.length && (S.run != g_see.run || frame > g_see.base + g_see.length + 45)) {
        g_see.on = false;
        auto c = g_sets.find(g_see.who);
        if (c != g_sets.end() && c->second.count(g_see.slot)) {
            Rec& r = c->second[g_see.slot];
            std::vector<Seen> seen;
            for (auto& mv : g_see.moves) seen.push_back({(int)(mv.first - (uint32_t)g_see.base), mv.second});
            const std::string label = seen.empty() ? r.label : Describe(r.words, seen);
            if (!g_see.play || label != r.label) Log("drec: slot %d does '%s' (%d moves seen; from the inputs: '%s')", g_see.slot + 1, label.c_str(), (int)seen.size(), r.label.c_str());
            if ((int)r.words.size() == g_see.length && label != r.label) { r.label = label; Save(); }
        }
    }
    const Rec* old = S.mode == Mode::Play && S.run != g_see.run ? Find(S.slot) : nullptr;
    if (old && old->label != Describe(old->words, {})) old = nullptr;
    if ((recording || old) && !g_see.on) {
        const uint64_t n = old ? S.idx : g_rec.Data().size();
        g_see.on = true; g_see.play = old != nullptr; g_see.run = S.run; g_see.who = Who(); g_see.slot = S.slot; g_see.base = frame > n ? frame - n : 0;
        g_see.length = old ? (int)old->words.size() : 0; g_see.moves.clear();
    }
    if (!g_see.on) return;
    for (const MeterSeg& sg : m.segs)
        if (sg.frame >= g_see.base && (!g_see.length || sg.frame <= g_see.base + g_see.length + 20)) g_see.moves[sg.frame] = hudm::ScreenName(sg.name);
}
void Tick(bool offlinePractice, const std::string& p1, const std::string& p2, const PlayerMeter meters[2], uint64_t meterFrame) {
    if (!g_ready) return;
    if (offlinePractice) revn::PracticeInfo();   // found once, here rather than on the game thread
    std::lock_guard<std::mutex> l(g_mtx);
    if (g_down) return;
    if (!g_loaded) Load();
    g_allowed = offlinePractice;
    if (!offlinePractice) return;
    const std::string* n[2] = {&p1, &p2};
    for (int i = 0; i < 2; ++i) {
        if (n[i]->empty()) continue;
        std::string w = *n[i];
        for (char& c : w) if ((unsigned char)c <= ' ') c = '_';
        if (w != g_who[i]) { g_who[i] = w; if (g_cfg.verboseLog) Log("drec: P%d is %s", i + 1, w.c_str()); }
    }
    SeeMoves(meters[S.dummy], meterFrame);
}
void Shutdown() {
    if (!g_ready) return;
    { std::lock_guard<std::mutex> l(g_mtx); g_down = true; g_idle = S.mode == Mode::None && !g_block.want; }
    for (int i = 0; i < 50; ++i) {   // the game thread gives the dummy back on its next tick
        { std::lock_guard<std::mutex> l(g_mtx); if (g_idle) return; }
        Sleep(10);
    }
    Log("drec: the game did not run a tick - the dummy keeps the last controller");
}

Options GetOptions() { std::lock_guard<std::mutex> l(g_mtx); return g_opt; }
void SetOptions(const Options& o) { std::lock_guard<std::mutex> l(g_mtx); g_opt = o; }
Slot GetSlot(int slot) {
    std::lock_guard<std::mutex> l(g_mtx);
    Slot s;
    if (Rec* r = Find(slot)) { s.filled = true; s.mix = r->mix; s.chance = r->chance; s.seconds = r->words.size() / 60.f; s.what = r->label; }
    return s;
}
static std::string NameOf(std::string w) {   // "char_superman_mstr" -> "SUPERMAN"
    if (w.compare(0, 5, "char_") == 0) w = w.substr(5);
    const size_t m = w.rfind("_mstr");
    if (m != std::string::npos) w = w.substr(0, m);
    for (char& c : w) c = c == '_' ? ' ' : (char)toupper((unsigned char)c);
    return w;
}
std::string DummyName() { std::lock_guard<std::mutex> l(g_mtx); return NameOf(g_who[S.dummy]); }
void SetMix(int slot, bool on) { std::lock_guard<std::mutex> l(g_mtx); if (Rec* r = Find(slot)) if (r->mix != on) { r->mix = on; Save(); } }
void SetChance(int slot, Chance c) { std::lock_guard<std::mutex> l(g_mtx); if (Rec* r = Find(slot)) if (r->chance != c) { r->chance = c; Save(); } }
void Delete(int slot) {
    std::lock_guard<std::mutex> l(g_mtx);
    if (!Find(slot)) return;
    g_sets[Who()].erase(slot);
    g_played.Forget(slot);
    Log("drec: slot %d of %s deleted", slot + 1, Who().c_str());
    Save();
}
void Record(int slot) { std::lock_guard<std::mutex> l(g_mtx); if (slot >= 0 && slot < kSlots) { g_wantRec = slot; g_wantPlay = -1; g_wantUnpause = true; } }
void Play(int slot) { std::lock_guard<std::mutex> l(g_mtx); if (Find(slot)) { g_wantPlay = slot; g_wantRec = -1; g_wantUnpause = true; } }
void PressRecord(bool fromMenu) { std::lock_guard<std::mutex> l(g_mtx); if (g_ready) { g_pressRec = true; if (fromMenu) g_wantUnpause = true; } }
void PressPlay(bool fromMenu) { std::lock_guard<std::mutex> l(g_mtx); if (g_ready) { g_pressPlay = true; if (fromMenu) g_wantUnpause = true; } }
void SetRandom(bool on) {   // from AI OPTIONS: it starts when the fight goes on
    std::lock_guard<std::mutex> l(g_mtx);
    if (on && !g_on) RandomStart(); else if (!on) RandomStop("AI OPTIONS");
}
int EnemyTypeNow() { const uintptr_t gpi = revn::PracticeInfo(); return gpi ? EnemyType(gpi, 1 - S.dummy) : 0; }
void KeepAfterLoad(int type, bool random) { std::lock_guard<std::mutex> l(g_mtx); g_after.type = type; g_after.random = random; g_after.ticks = 20; }
bool EnemyTypeOk() { const uintptr_t gpi = revn::PracticeInfo(); const int t = gpi ? EnemyType(gpi, 1 - S.dummy) : 0; return t != 3 && t != 4; }
bool RandomOn() { std::lock_guard<std::mutex> l(g_mtx); return g_on; }

View GetView() {
    std::lock_guard<std::mutex> l(g_mtx);
    View v;
    v.recKey = KeyName(g_opt.rec, "F9"); v.playKey = KeyName(g_opt.play, "F10");
    v.who = NameOf(g_who[S.dummy]);
    if (!g_ready || !g_allowed) return v;
    for (int i = 0; i < kSlots; ++i) { Rec* r = Find(i); v.filled[i] = r != nullptr; v.play[i] = r && r->mix; }
    const ULONGLONG now = GetTickCount64();
    if (S.mode == Mode::Record) {
        v.kind = g_rec.GetState() == Recorder::State::Recording ? View::Kind::Recording : View::Kind::Armed;
        v.slot = S.slot; v.seconds = g_rec.Data().size() / 60.f;
    } else if (now < g_msgUntil) { v.kind = View::Kind::Note; v.text = g_msg; }
    else if (now < g_savedUntil && Find(g_saved)) { v.kind = View::Kind::Saved; v.slot = g_saved; v.seconds = Find(g_saved)->words.size() / 60.f; v.text = Find(g_saved)->label; }
    else if (g_on) {
        v.kind = View::Kind::Random;
        const int busy = g_opt.show != Show::RightAway ? -1 : S.mode == Mode::Play ? S.slot : g_played.Busy();
        v.lit = g_opt.show == Show::Never ? -1 : busy >= 0 ? busy : g_played.Shown();
        if (!Find(v.lit)) v.lit = -1;
        static const char* const kWaits[] = {"PLAYS AGAIN AND AGAIN", "PLAYS WHEN IT GETS UP", "PLAYS AFTER IT BLOCKED", "PLAYS AFTER IT WAS HIT"};
        if (v.lit < 0) v.lead = kWaits[(int)g_opt.when];
        else { v.lead = "SLOT " + std::to_string(v.lit + 1) + (busy >= 0 ? ":" : " PLAYED:"); v.text = Find(v.lit)->label; }
    }
    return v;
}

void Command(const std::string& args) {
    std::stringstream ss(args);
    std::string cmd;
    int a = 0, b = 0;
    ss >> cmd;
    if (cmd == "type") { ss >> a; KeepAfterLoad(a, false); return; }   // type <0-2>: ENEMY TYPE
    if (cmd == "set") {   // set <slot 1-6> <word*frames> ...
        ss >> a;
        std::string rest;
        std::getline(ss, rest);
        std::lock_guard<std::mutex> l(g_mtx);
        Stored s;
        if (!ParseLine(Who() + " " + std::to_string(a - 1) + " 1" + rest, s)) { Log("drec: set: not a recording"); return; }
        Rec& r = g_sets[s.who][s.slot];
        r.words = s.words; r.mix = true; r.chance = Chance::Normal; r.label = Describe(r.words, {});
        Log("drec: set slot %d of %s: %d frames", a, s.who.c_str(), (int)r.words.size());
        return;
    }
    if (cmd == "press") { std::string w; ss >> w; if (w == "rec") PressRecord(); else PressPlay(); Log("drec: %s", args.c_str()); return; }
    ss >> a >> b;
    if (cmd == "rec") Record(a - 1);
    else if (cmd == "play") Play(a - 1);
    else if (cmd == "del") Delete(a - 1);
    else if (cmd == "mix") SetMix(a - 1, b != 0);
    else if (cmd == "chance") SetChance(a - 1, (Chance)(b < 0 || b > 2 ? 0 : b));
    else {
        std::lock_guard<std::mutex> l(g_mtx);
        if (cmd == "when") g_opt.when = (When)(a < 0 || a > 3 ? 0 : a);
        else if (cmd == "show") g_opt.show = (Show)(a < 0 || a > 2 ? 0 : a);
        else if (cmd == "btn") { g_opt.rec = (Btn)a; g_opt.play = (Btn)b; }
        else if (cmd == "state") {
            const uintptr_t gpi = revn::PracticeInfo();
            Log("drec: state: random %d, mode %d, slot %d, last %d, dummy P%d %s, block mode %d", (int)g_on, (int)S.mode, S.slot + 1, g_played.Shown() + 1, S.dummy + 1, Who().c_str(),
                gpi ? (int)mem::ReadOr<int8_t>(gpi + 0x48 + (1 - S.dummy) * 0x40 + 6, -1) : -1);
            for (int i = 0; i < kSlots; ++i) if (Rec* r = Find(i)) Log("drec: state: slot %d %s x%d '%s' %d frames", i + 1, r->mix ? "PLAY" : "OFF", Weight(r->chance), r->label.c_str(), (int)r->words.size());
            return;
        }
        else if (cmd == "reset") g_opt.reset = a != 0;
        else if (cmd == "gap") g_opt.gap = (Gap)(a < 0 || a > 3 ? 0 : a);
        else if (cmd == "dbg") { g_dbg = a == 1; g_dbgFlags = a == 2; }
        else { Log("drec: unknown command '%s'", cmd.c_str()); return; }
    }
    Log("drec: %s", args.c_str());
}

}
