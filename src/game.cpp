#include "game.h"
#include "bot.h"
#include "config.h"
#include "memory.h"
#include "boxes.h"
#include "ij2.h"
#include <windows.h>
#include <algorithm>
#include "log.h"
#include "movelist.h"
#include "buffer.h"
#include <xinput.h>

GameState g_game;

static const size_t kHistory = 120;

// ---- advanced meter bookkeeping (cells + move starts), shared by both classifiers ----
static fc::Kind BaseKind(FState f) {
    switch (f) {
    case FState::Idle: return fc::Kind::Idle;
    case FState::Startup: return fc::Kind::Startup;
    case FState::Active: return fc::Kind::Active;
    case FState::Recovery: return fc::Kind::Recovery;
    case FState::Hitstun: return fc::Kind::HitStun;
    case FState::Blockstun: return fc::Kind::BlockStun;
    default: return fc::Kind::None;
    }
}
static const size_t kCells = 240;   // 4 seconds: the advanced panel draws up to 120 at full width, more at half width
static const int kIdleHold = 40;   // frames both fighters must be free before the advanced timeline stops
static int g_bothIdle = 0;
static void StageCell(PlayerMeter& m, FState f, uint32_t flags) {
    m.stage = fc::Cell();
    m.stage.kind = fc::Next(m.kt, BaseKind(f), flags, m.stageBack);
    m.stage.flags = m.pendFlags;
    m.stage.frame = (uint32_t)g_game.logicalFrame;
    m.pendFlags = 0;
    m.staged = true;
}
// Once per frame, after both fighters are classified. Like Street Fighter 6's frame meter, the timeline stands still
// while nothing happens and starts again from the left with the next action, so the last exchange stays readable.
static void CommitCells() {
    bool idle = true;
    for (PlayerMeter& m : g_game.meter) {
        if (!m.staged) { m.stage = fc::Cell(); m.stage.frame = (uint32_t)g_game.logicalFrame; m.stageBack = 0; }
        if ((m.stage.kind != fc::Kind::Idle && m.stage.kind != fc::Kind::None) || m.stage.flags) idle = false;
    }
    if (idle && ++g_bothIdle > kIdleHold) {
        g_game.cellsHeld = true;
    } else {
        if (!idle) {
            if (g_game.cellsHeld) { for (PlayerMeter& m : g_game.meter) m.cells.clear(); g_game.cellsCut = false; }
            g_bothIdle = 0;
            g_game.cellsHeld = false;
        }
        for (PlayerMeter& m : g_game.meter) {
            for (int i = 1; i <= m.stageBack && i <= (int)m.cells.size(); ++i)
                if (m.cells[m.cells.size() - i].kind == fc::Kind::Idle) m.cells[m.cells.size() - i].kind = fc::Kind::Down;
            m.cells.push_back(m.stage);
            while (m.cells.size() > kCells) { m.cells.pop_front(); g_game.cellsCut = true; }
        }
    }
    for (PlayerMeter& m : g_game.meter) { m.staged = false; m.stageBack = 0; }
}
// a move begins `framesAgo` frames before the frame being classified (0 = this frame)
static void MarkMoveStart(PlayerMeter& m, int framesAgo, bool chained) {
    const uint8_t fl = fc::kMoveStart | (chained ? fc::kChained : 0);
    if (framesAgo <= 0) m.pendFlags |= fl;
    else if (framesAgo <= (int)m.cells.size()) {
        m.cells[m.cells.size() - framesAgo].flags |= fl;
        // those frames were recorded as the old move's recovery before the new move was recognised: they are its start-up
        for (int i = 1; i <= framesAgo; ++i)
            if (m.cells[m.cells.size() - i].kind == fc::Kind::Recovery) m.cells[m.cells.size() - i].kind = fc::Kind::Startup;
    }
    MeterSeg sg;
    sg.frame = (uint32_t)g_game.logicalFrame - (uint32_t)(framesAgo > 0 ? framesAgo : 0);
    m.segs.push_back(sg);
    while (m.segs.size() > 16) m.segs.pop_front();
}
static void NameSeg(PlayerMeter& m, const std::string& name) {
    if (!m.segs.empty() && !name.empty()) m.segs.back().name = name;
}

const char* FStateName(FState s) {
    switch (s) {
    case FState::Idle: return "Idle";
    case FState::Startup: return "Startup";
    case FState::Active: return "Active";
    case FState::Recovery: return "Recovery";
    case FState::Hitstun: return "Stun/Busy";
    case FState::Blockstun: return "Blockstun";
    default: return "-";
    }
}

static bool ReadI(const mem::ExprPtr& e, const mem::EvalCtx& c, int& out) {
    if (!e) return false;
    uintptr_t a = e->Eval(c);
    return a && mem::Read(a, out);
}
static bool ReadF(const mem::ExprPtr& e, const mem::EvalCtx& c, float& out) {
    if (!e) return false;
    uintptr_t a = e->Eval(c);
    return a && mem::Read(a, out);
}

static void SamplePlayer(int idx, const mem::EvalCtx& base) {
    PlayerSample& s = g_game.p[idx];
    s = PlayerSample();
    mem::EvalCtx c = base;
    c.self = idx == 0 ? base.p1 : base.p2;
    s.object = c.self;
    if (!c.self) return;
    s.valid = true;
    ReadF(g_cfg.posX, c, s.pos[0]);
    ReadF(g_cfg.posY, c, s.pos[1]);
    ReadF(g_cfg.posZ, c, s.pos[2]);
    s.hasState = ReadI(g_cfg.state, c, s.state);
    s.hasMoveFrame = ReadI(g_cfg.moveFrame, c, s.moveFrame);
    ReadI(g_cfg.hitstun, c, s.hitstun);
    ReadI(g_cfg.blockstun, c, s.blockstun);

    int v = 0;
    if (ReadI(g_cfg.actionable, c, v)) { s.actionable = v != 0; s.hasActionable = true; }
    else if (s.hasState && !g_cfg.idleStates.empty()) {
        s.actionable = std::find(g_cfg.idleStates.begin(), g_cfg.idleStates.end(), s.state) != g_cfg.idleStates.end();
        s.hasActionable = true;
    }
    if (ReadI(g_cfg.attackActive, c, v)) { s.attackActive = v != 0; s.hasActive = true; }
    else if (BoxesPlayerHasActiveHit(idx + 1, base)) { s.attackActive = true; s.hasActive = true; }
}

static void Classify(int idx) {
    PlayerSample& s = g_game.p[idx];
    PlayerMeter& m = g_game.meter[idx];
    if (!s.valid) { s.fstate = FState::None; return; }
    // A new move starts with no active frames seen yet; without this the first
    // startup frame would be misread as recovery from the previous move.
    if (!m.inMove) m.seenActive = false;

    if (s.hitstun > 0) s.fstate = FState::Hitstun;
    else if (s.blockstun > 0) s.fstate = FState::Blockstun;
    else if (s.attackActive) s.fstate = FState::Active;
    else if (!s.actionable) s.fstate = m.seenActive ? FState::Recovery : FState::Startup;
    else s.fstate = FState::Idle;

    bool attacking = s.fstate == FState::Startup || s.fstate == FState::Active || s.fstate == FState::Recovery;
    if (attacking) {
        if (!m.inMove) {
            m.inMove = true; m.seenActive = false;
            m.moveFrames = m.activeFrames = m.recoveryFrames = m.startupFrames = 0;
            MarkMoveStart(m, 0, false);
        }
        m.moveFrames++;
        if (s.fstate == FState::Active) {
            if (!m.seenActive) m.startupFrames = m.moveFrames; // first active frame number
            m.seenActive = true;
            m.activeFrames++;
        } else if (s.fstate == FState::Recovery) {
            m.recoveryFrames++;
        }
    } else if (m.inMove) {
        m.inMove = false;
        m.last.valid = m.seenActive;
        m.last.startup = m.startupFrames;
        m.last.active = m.activeFrames;
        m.last.recovery = m.recoveryFrames;
        m.last.total = m.moveFrames;
    }

    bool act = s.fstate == FState::Idle;
    if (act && !m.wasActionable) m.actionableSince = g_game.logicalFrame;
    m.wasActionable = act;

    m.history.push_back(s.fstate);
    while (m.history.size() > kHistory) m.history.pop_front();
    StageCell(m, s.fstate, 0);
}

// ---------------------------------------------------------------------------------------------
// Advantage, measured per "episode": from the moment the defender gets stunned until it is free.
//   advantage = defender free frame - attacker's FIRST free frame after the stun began
// Knockdown (defender flags with 0x8 = grounded): the game's frame data counts up to the
// wake-up start (0x6202), so KD advantage = (wake-up start - 1) - attacker free.
// Delayed wake-up only lengthens the grounded phase: delay = grounded frames - shortest seen
// for that move, reported separately.
// Short gaps (<=3 frames of 0 flags) inside a stun (knockdown -> wake-up) are not "free".
std::map<uint64_t, int> g_minGround;   // per (character, move id, pre-ground hitstun): shortest grounded time (no delay)
// ---- persistent per-character move cache (IJ2FrameLab_movecache.txt next to the mod) ----
static uint32_t g_charKey[2] = {0, 0};
static std::map<uint64_t, MoveStats> g_clean;          // (charKey << 32 | moveId) -> clean whiff/block stats
static std::string CachePath() { return g_cfg.baseDir + "IJ2FrameLab_movecache.txt"; }
static void CacheLoad() {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    FILE* f = fopen(CachePath().c_str(), "r");
    if (!f) return;
    char t;
    unsigned long long k;
    int a, b, c, d, e;
    while (fscanf(f, " %c %llx %d %d %d %d %d", &t, &k, &a, &b, &c, &d, &e) >= 3) {
        if (t == 'D') { MoveStats m; m.valid = true; m.startup = a; m.active = b; m.recovery = c; m.total = d; g_clean[k] = m; }
        else if (t == 'G') { g_minGround[k] = a; }
        int ch; while ((ch = fgetc(f)) != EOF && ch != '\n') {}
    }
    fclose(f);
    Log("movecache: %d moves loaded", (int)g_clean.size());
}
static void CacheAppend(char t, uint64_t k, int a, int b = 0, int c = 0, int d = 0) {
    FILE* f = fopen(CachePath().c_str(), "a");
    if (!f) return;
    fprintf(f, "%c %llx %d %d %d %d 0\n", t, (unsigned long long)k, a, b, c, d);
    fclose(f);
}


// ---------------------------------------------------------------------------------------------
struct Episode {
    bool active = false;
    uint64_t start = 0;
    bool blocked = false, kd = false;
    int grounded = 0;
    uint64_t wakeStart = 0;
    bool attackerFreeKnown = false;
    uint64_t attackerFree = 0;
    bool freePending = false;
    uint64_t freeAt = 0;
    int freeRun = 0;
    int attackerMove = -1;
    int preGround = 0;        // hitstun frames before landing - identifies the knockdown together with the move id
    bool cinematic = false;   // throw / super cinematic (0x10000) - no advantage reported
    bool reported = false;    // knockdown result already shown (at wake-up start)
    bool savedFreeKnown = false;   // attacker's free frame before a new move started mid-interaction: if that move
    uint64_t savedFree = 0;        // does not connect before the knockdown (e.g. a meaty / trap), it stays the reference
    std::vector<int> gaps;    // defender free frames between consecutive stuns (string / multi-hit gaps)
};
static Episode g_ep[2];                  // indexed by defender
static bool g_needContact[2];            // a knockdown was closed early by a new attack: next episode needs real contact
static std::string g_flagLog[2];
static const int kGapTolerance = 3;

static void ReportEpisode(int df) {
    Episode& E = g_ep[df];
    int at = 1 - df;
    PlayerMeter& A = g_game.meter[at];
    E.reported = true;
    A.liveCell = -1;
    if (!A.attacked) return;
    int adv;
    int delay = 0;
    if (E.kd && E.wakeStart) {
        adv = (int)((int64_t)E.wakeStart - 1 - (int64_t)E.attackerFree);
        uint64_t key = (((uint64_t)(uint32_t)A.moveId << 32) | (uint32_t)E.preGround) ^ ((uint64_t)g_charKey[at] * 0x9E3779B97F4A7C15ull);
        CacheLoad();
        int& mg = g_minGround[key];
        if (mg == 0 || E.grounded < mg) { mg = E.grounded; CacheAppend('G', key, mg); }
        delay = E.grounded - mg;
        adv -= delay;
    } else {
        adv = (int)((int64_t)E.freeAt - (int64_t)E.attackerFree);
    }
    bool blocked = E.blocked;
    A.gaps = E.gaps;
    A.gapsBlocked = blocked;
    if (!E.gaps.empty()) {
        std::string g;
        for (int x : E.gaps) g += " " + std::to_string(x);
        Log("gaps: P%d %s string gaps (free frames):%s", at + 1, blocked ? "BLOCK" : "HIT", g.c_str());
    }
    // only the result of the latest interaction is shown: a blocked one clears the hit value and vice versa
    if (blocked) { A.blockAdv = adv; A.blockValid = true; A.hitValid = false; }
    else { A.hitAdv = adv; A.hitValid = true; A.hitKD = E.kd; A.kdDelay = delay; A.blockValid = false; }
    g_game.adv.attacker = at; g_game.adv.value = adv; g_game.adv.blocked = blocked; g_game.adv.kd = E.kd;
    g_game.adv.attackerFree = E.attackerFree; g_game.adv.frame = g_game.logicalFrame;
    g_game.adv.seq++;
    Log("adv: P%d %s%s%s %+d (delay %d, grounded %d, preground %d, attacker free @%llu, defender free @%llu, wake @%llu)%s", at + 1,
        blocked ? "BLOCK" : "HIT", E.kd ? " KD" : "", E.cinematic ? " CINEMATIC" : "", adv, delay, E.grounded, E.preGround, (unsigned long long)E.attackerFree,
        (unsigned long long)E.freeAt, (unsigned long long)E.wakeStart, A.canceled ? " canceled" : "");
    if (g_logVerbose) {
        Log("  P%d flags: %s", at + 1, g_flagLog[at].c_str());
        Log("  P%d flags: %s", df + 1, g_flagLog[df].c_str());
    }

    // move cache (for CANCEL) + cancel advantage
    auto& cache = g_game.moveCache[at];
    if (!A.canceled) {
        if (A.firstMoveId >= 0 && A.firstMove.valid) {
            MoveCacheEntry& e = cache[A.firstMoveId];
            e.total = A.firstMove.total;
            if (blocked) { e.blockAdv = adv; e.hasBlock = true; } else { e.hitAdv = adv; e.hasHit = true; }
        }
        A.cancelValid = false; A.cancelUnknown = false;   // nothing was cancelled this time: do not keep showing the last cancel
    } else {
        auto it = cache.find(A.cancelFrom);
        bool have = it != cache.end() && it->second.total > 0 && (blocked ? it->second.hasBlock : it->second.hasHit);
        if (have) {
            const MoveCacheEntry& e = it->second;
            A.cancelAdv = (blocked ? e.blockAdv : e.hitAdv) + (e.total - A.cancelFrame);
            A.cancelValid = true; A.cancelUnknown = false;
        } else { A.cancelValid = false; A.cancelUnknown = true; }
    }
    A.attacked = false;
    A.canceled = false;
    A.firstMoveId = -1;
    A.firstMove = MoveStats();
}

static void FinishEpisode(int df) {
    Episode& E = g_ep[df];
    if (!E.reported) ReportEpisode(df);
    E.active = false;
    g_game.meter[1 - df].liveCell = -1;
}

// The fighter cannot act because of the opponent. FState::Hitstun also stands for "busy with something else": a defender who
// walks, dashes or jumps the moment the stun ends is free, however long that takes.
static bool Stunned(const PlayerSample& s) {
    if (s.fstate == FState::Blockstun) return true;
    return s.fstate == FState::Hitstun && (s.state == 0 || fc::Reacting((uint32_t)s.state));
}

static void UpdateAdvantage() {
    if (!g_game.p[0].valid || !g_game.p[1].valid) return;
    uint64_t now = g_game.logicalFrame;
    for (int df = 0; df < 2; ++df) {
        int at = 1 - df;
        Episode& E = g_ep[df];
        const PlayerSample& D = g_game.p[df];
        PlayerMeter& A = g_game.meter[at];
        bool dStunned = Stunned(D);
        bool aFree = A.wasActionable;

        if (!E.active) {
            // (a move already running when the previous knockdown was reported - a meaty - still counts)
            if (!dStunned || !(A.attacked || (g_needContact[df] && A.inMove))) continue;
            // right after a knockdown the defender still reads as stunned while getting up: only a real
            // contact (not a meaty whiff) opens the next interaction
            if (g_needContact[df] && !A.contactThisMove) continue;
            if (g_needContact[df]) A.attacked = true;   // the meaty move started before the knockdown result cleared it
            g_needContact[df] = false;
            E = Episode();
            E.active = true;
            E.start = now;
            E.attackerMove = A.moveId;
            g_flagLog[0].clear(); g_flagLog[1].clear();
            if (aFree) { E.attackerFreeKnown = true; E.attackerFree = A.actionableSince; }   // e.g. projectile hit after recovery
        }
        // per-frame bookkeeping
        for (int i = 0; i < 2; ++i) {
            if (g_flagLog[i].size() < 6000) {
                char t[16];
                const char* st = "-";
                switch (g_game.p[i].fstate) {
                case FState::Startup: st = "S"; break; case FState::Active: st = "A"; break; case FState::Recovery: st = "R"; break;
                case FState::Hitstun: st = "H"; break; case FState::Blockstun: st = "B"; break; case FState::Idle: st = "."; break; default: break;
                }
                snprintf(t, sizeof(t), "%s%X ", st, (unsigned)g_game.p[i].state);
                g_flagLog[i] += t;
            }
        }
        if (D.fstate == FState::Blockstun) E.blocked = true;
        bool grounded = fc::OnGround((uint32_t)D.state);
        if ((D.state & 0x10000) || (g_game.p[at].state & 0x10000)) E.cinematic = true;
        if (grounded) { E.kd = true; E.grounded++; E.wakeStart = 0; }
        else if (!E.kd && dStunned) E.preGround++;
        else if (E.kd && E.grounded > 0 && E.wakeStart == 0 && D.state != 0) E.wakeStart = now;   // first wake-up frame
        {
            FState af = g_game.p[at].fstate;
            // combo / string continues: the attacker's free frame has to come after their last move
            // (not once the defender is on the ground: a meaty / OTG attempt during the knockdown must not
            //  move the knockdown's reference point)
            if (!E.reported && !E.kd && (af == FState::Startup || af == FState::Active)) {
                if (E.attackerFreeKnown) { E.savedFreeKnown = true; E.savedFree = E.attackerFree; }
                E.attackerFreeKnown = false;
            }
            // the new move connected while the defender was still in the air / in hitstun: a real combo continuation
            if (!E.kd && A.contactThisMove && (af == FState::Startup || af == FState::Active || af == FState::Recovery)) E.savedFreeKnown = false;
            // knocked down and getting up while the attacker is busy with something that never touched them
            // (meaty projectile, trap, whiffed follow-up): the knockdown counts from when they were free before it
            if (E.kd && E.wakeStart && !E.reported && !E.attackerFreeKnown && E.savedFreeKnown) {
                E.attackerFreeKnown = true;
                E.attackerFree = E.savedFree;
            }
        }
        if (!E.attackerFreeKnown && aFree) { E.attackerFreeKnown = true; E.attackerFree = A.actionableSince; }

        // knockdown: the result is final as soon as the defender starts getting up (first non-grounded frame)
        if (E.kd && E.wakeStart && !E.reported && E.attackerFreeKnown) ReportEpisode(df);
        // knockdown already reported and the attacker starts something new while the defender is still getting
        // up: close it now, so the next combo / string gets its own result instead of being swallowed
        if (E.reported && E.kd && E.wakeStart) {
            FState af = g_game.p[at].fstate;
            if (af == FState::Startup || af == FState::Active) { FinishEpisode(df); g_needContact[df] = true; continue; }
        }
        // the defender was free first and hit the attacker, who was still recovering: a punish. When the attacker would have been
        // free is not known (what comes now is the punish's own stun), so there is no advantage to report
        if (!E.reported && !E.attackerFreeKnown && E.freePending && Stunned(g_game.p[at])) {
            A.gaps = E.gaps; A.gapsBlocked = E.blocked;
            A.hitValid = A.blockValid = A.cancelValid = A.cancelUnknown = false;
            A.liveCell = -1;
            A.attacked = A.canceled = false;
            A.firstMoveId = -1;
            A.firstMove = MoveStats();
            E.active = false;
            Log("adv: P%d punished after %s, free frames of P%d before it: %d", at + 1, E.blocked ? "BLOCK" : "HIT", df + 1, (int)(now - E.freeAt));
            continue;
        }
        if (dStunned) {
            if (E.freePending && E.freeRun > 0) E.gaps.push_back(E.freeRun);   // defender was free, then got hit / blocked again
            E.freePending = false;
            E.freeRun = 0;
            A.liveKD = E.kd;
            if (E.attackerFreeKnown && !E.reported) { A.liveCell = E.blocked ? 1 : 0; A.liveAdv = (int)(now - E.attackerFree) + 1; }
        } else {
            if (!E.freePending) { E.freePending = true; E.freeAt = now; E.freeRun = 0; }
            E.freeRun++;
            // a new hit from the attacker restarts naturally (dStunned again); short gaps are ignored
            // both fighters free at the same time = the interaction is over (a new attack after that is a new one)
            if (E.attackerFreeKnown && aFree) FinishEpisode(df);
            else if (E.freeRun > kGapTolerance && E.attackerFreeKnown) FinishEpisode(df);
            else if (E.freeRun > 240) FinishEpisode(df);
        }
    }
}

// ---- demo: scripted pattern so the overlay can be checked with no offsets
static void DemoSample() {
    static const struct { FState s; int n; } p1seq[] = {
        {FState::Idle, 20}, {FState::Startup, 9}, {FState::Active, 3}, {FState::Recovery, 20}, {FState::Idle, 30}};
    static const struct { FState s; int n; } p2seq[] = {
        {FState::Idle, 29}, {FState::Blockstun, 19}, {FState::Idle, 34}};
    auto pick = [](auto& seq, int len, uint64_t f) {
        int total = 0;
        for (int i = 0; i < len; ++i) total += seq[i].n;
        int t = (int)(f % total);
        for (int i = 0; i < len; ++i) { if (t < seq[i].n) return seq[i].s; t -= seq[i].n; }
        return FState::Idle;
    };
    for (int i = 0; i < 2; ++i) {
        PlayerSample& s = g_game.p[i];
        s = PlayerSample();
        s.valid = true;
        FState st = i == 0 ? pick(p1seq, 5, g_game.logicalFrame) : pick(p2seq, 3, g_game.logicalFrame);
        s.attackActive = st == FState::Active;
        s.actionable = st == FState::Idle;
        s.blockstun = st == FState::Blockstun ? 1 : 0;
        Classify(i);
    }
    CommitCells();
    UpdateAdvantage();
}

// ---- native Injustice 2 path
static int g_prevMelee[2] = {-1, -1};
static uintptr_t g_prevMeleePtr[2] = {0, 0};
static uint64_t g_lastIJ2Tick = 0;

// ---- the game's move list -----------------------------------------------------------------------------
// Which move it is comes from the game's own ids (movename, ij2::PlayerSnap::move). The numbers of the list are shown only for
// the entry of that very move; nothing is looked for by start-up or by the buttons pressed.
static std::map<std::string, movelist::Entry> g_table;
static int g_tableGen = -1;
static const movelist::Entry* ListEntry(const mvn::Move& mv) {   // nullptr = none, or it has no numbers to show
    if (movelist::Generation() != g_tableGen) { g_table = movelist::Table(); g_tableGen = movelist::Generation(); }
    if (mv.entry.empty()) return nullptr;
    auto it = g_table.find(mv.entry);
    return it != g_table.end() && it->second.numbers ? &it->second : nullptr;
}
static bool AirName(const std::string& n) { return n.find("AIR") != std::string::npos; }
static int WindowEnd(const mvn::Move& mv) {   // of a normal / string hit: frames until its active window is over, -1 = not known
    const movelist::Entry* e = mv.special ? nullptr : ListEntry(mv);
    return e ? e->startup + e->active : -1;
}
// multi: only the first hit's numbers are in the list. cut: the move connected or was cancelled, so it was not seen in full
static void ApplyList(MoveStats& ms, const mvn::Move& mv, bool multi, bool hit) {
    ms.name = mv.name;
    ms.off = false;
    const movelist::Entry* e = ms.valid ? ListEntry(mv) : nullptr;
    if (!e) return;
    ms.off = true;
    ms.offName = e->name;
    ms.offType = e->type; ms.offStartup = e->startup; ms.offActive = e->active; ms.offRecovery = e->recovery;
    ms.offBlock = e->blockAdv; ms.offHit = e->hitAdv; ms.offCancel = e->cancel;
    // specials, air attacks (they end on landing) and moves of several hits: compare the start-up only
    const bool lax = mv.special || multi || AirName(e->name) || hit || ms.fromCache;
    ms.offMismatch = std::abs(ms.startup - 1 - e->startup) > 1 || (!lax && (ms.active != e->active || (!ms.chained && std::abs(ms.recovery + 1 - e->recovery) > 1)));
}

// Store the stats of the move that just ended (or was chained / canceled into the next one).
static void FinalizeMove(int idx, PlayerMeter& m, bool chained) {
    m.last.valid = m.seenActive;
    m.last.startup = m.startupFrames;
    // active = first to last active frame (moves made of several hitboxes have gaps inside their active window)
    m.last.active = m.seenActive ? m.lastActive - m.firstActive + 1 : 0;
    m.last.recovery = m.seenActive ? m.moveFrames - m.lastActive : 0;
    m.last.total = m.moveFrames;
    m.last.fromCache = false;
    m.last.hitOn = 0;
    const int rawActive = m.last.active;   // hitbox frames as measured: on contact the game stops the hitbox there
    m.last.chained = chained;
    if (m.firstMoveId < 0) { m.firstMoveId = m.moveId; m.firstMove = m.last; }
    // On hit the game truncates active at contact and adds hitstop to recovery; show the clean
    // numbers from a whiff/block of the same move when we have them.
    // Kept per character and saved to disk, so a move only has to be seen clean once - ever.
    CacheLoad();
    uint64_t ck = ((uint64_t)g_charKey[idx] << 32) | (uint32_t)m.moveId;
    if (!m.stretch.move.entry.empty() || m.segIndex > 0 || chained) {
        // moves the list has, string hits, chained hits: never substitute (all hits of a string share one move id)
    } else if (!m.hitThisMove && m.last.valid && m.moveId != -1 && g_charKey[idx]) {
        auto it = g_clean.find(ck);
        bool changed = it == g_clean.end() || it->second.startup != m.last.startup || it->second.active != m.last.active ||
                       it->second.recovery != m.last.recovery;
        g_clean[ck] = m.last;
        if (changed) CacheAppend('D', ck, m.last.startup, m.last.active, m.last.recovery, m.last.total);
    } else if (m.hitThisMove && m.moveId != -1) {
        auto it = g_clean.find(ck);
        if (it != g_clean.end()) { m.last = it->second; m.last.fromCache = true; m.last.chained = chained; }
    }
    bool wasHit = m.hitThisMove || m.contactThisMove;
    const int measuredActive = m.last.active;
    const bool exactKnown = m.segSpec && m.clockActive > 0 && m.segSpecEnd < 99999.f && !m.multiHit;
    if (exactKnown && wasHit && !m.last.fromCache && m.last.valid && m.clockActive > m.last.active) m.last.active = m.clockActive;
    // whiff: the full active window. On contact: the full window plus which of its frames connected.
    if (wasHit && m.last.valid && !m.multiHit && rawActive >= 1) m.last.hitOn = rawActive > m.last.active ? m.last.active : rawActive;
    m.hitThisMove = false;
    m.noHitbox = !m.last.valid;
    ApplyList(m.last, m.stretch.move, m.multiHit, wasHit);
    // On contact an attack without a clock window (weapon / projectile objects) is consumed, so its full window cannot be
    // measured on that attempt: use the game's own move-list value for the total. The connecting frame stays measured.
    if (wasHit && m.last.valid && !m.multiHit && !exactKnown && !m.last.fromCache && m.last.off && m.last.offActive > m.last.active)
        m.last.active = m.last.offActive;
    NameSeg(m, m.last.name);
    char offs[260] = "";
    snprintf(offs, sizeof(offs), " = %s", m.last.name.empty() ? "?" : m.last.name.c_str());
    if (m.last.off)
        snprintf(offs + strlen(offs), sizeof(offs) - strlen(offs), " | list %s %d/%d/%d blk %d hit %d cancel %d%s", m.last.offName.c_str(), m.last.offStartup, m.last.offActive,
                 m.last.offRecovery, m.last.offBlock, m.last.offHit, m.last.offCancel, m.last.offMismatch ? " MISMATCH" : "");
    char clk[96] = "";
    if (m.last.hitOn) { size_t n = strlen(offs); snprintf(offs + n, sizeof(offs) - n, " hiton %d", m.last.hitOn); }
    if (m.clockSeen) snprintf(clk, sizeof(clk), " clk[t0 %.0f win %.1f-%.1f in %d hbox %d%s]", m.clockT0, m.segSpec ? m.segSpecStart : 0.f, m.segSpec ? m.segSpecEnd : 0.f,
                              m.clockActive, measuredActive, m.multiHit ? " multi" : "");
    Log("move: P%d id %X startup %d active %d recovery %d total %d%s%s%s%s", idx + 1, (unsigned)m.moveId, m.last.startup, m.last.active,
        m.last.recovery, m.last.total, chained ? " (chained)" : "", wasHit ? " (hit)" : "", offs, clk);
    if (!m.clkTrace.empty()) Log("clktrace: %s", m.clkTrace.c_str());
}

static uint64_t g_traceTick = 0;   // frame counter of the tick being classified (diagnostics)
static bool OtherHit(int idx) { const PlayerSample& o = g_game.p[1 - idx]; return o.fstate == FState::Hitstun && Stunned(o); }
static void ClassifyIJ2(int idx, const ij2::PlayerSnap& ps) {
    PlayerSample& s = g_game.p[idx];
    s = PlayerSample();
    s.valid = ps.valid;
    s.object = ps.obj;
    s.pos[0] = ps.pos.x; s.pos[1] = ps.pos.y; s.pos[2] = ps.pos.z;
    s.state = (int)ps.stateFlags; s.hasState = true;
    s.moveFrame = ps.meleeState; s.hasMoveFrame = true;
    s.actionable = ps.stateFlags == 0; s.hasActionable = true;
    s.moveId = ps.moveId;
    PlayerMeter& m = g_game.meter[idx];
    if (!ps.valid) { s.fstate = FState::None; return; }

    // Knockdowns: 0x2000 = airborne, 0x4 = hit reaction -> 0x2004/0x2005 = knocked down; 0x100 = get-up.
    // (0x2001 alone is just a jump.) Between knockdown and get-up the flags read 0 for a couple
    // of frames - that is NOT free to act.
    bool kdForceIdleNow = false;
    if (false) m.inKnockdown = true;   // knockdown gaps are handled by the advantage episode logic
    if (m.inKnockdown) {
        if (ps.stateFlags & 0x100) m.sawGetup = true;
        if ((ps.stateFlags & 0x2000) && (ps.stateFlags & 0x1)) m.groundFrames++;
        if (ps.stateFlags == 0) {
            m.zeroRun++;
            if (m.sawGetup) { m.inKnockdown = false; m.sawGetup = false; m.zeroRun = 0; }
            else if (m.zeroRun >= 6) { m.inKnockdown = false; m.zeroRun = 0; kdForceIdleNow = true; } // no get-up phase seen
        } else {
            m.zeroRun = 0;
        }
    }
    // ---- attack state from this fighter's own attack objects (melee hitboxes, shaped hitboxes, projectiles) ----
    // state: 0 = startup, 1 = active, 2 = finished, 4 = connected
    bool attackFlag = (ps.stateFlags & 0x1000) != 0;
    bool anyActive = false, newObj = false;
    {
        std::map<uintptr_t, int> cur;
        for (auto& h : ps.hitObjs) {
            auto it = m.objState.find(h.first);
            int prevSt = it == m.objState.end() ? -99 : it->second;
            bool fresh = (prevSt == -99 && (h.second == 0 || h.second == 1 || (h.second == 4 && attackFlag))) ||
                         ((prevSt == 2 || prevSt == 4) && (h.second == 0 || h.second == 1));   // pooled object re-used
            if (fresh && attackFlag) newObj = true;
            if (h.second == 1) anyActive = true;
            // 4 = finished. Straight from startup (0) or brand new = it connected on its very first active frame;
            // from 1 it simply ended (with or without a hit) and this frame is no longer active.
            if (h.second == 4 && (prevSt == 0 || prevSt == -99) && attackFlag) anyActive = true;
            cur[h.first] = h.second;
        }
        m.objState.swap(cur);
    }
    if (ps.striking || (ps.contactNew && attackFlag)) anyActive = true;

    // a new hitbox after this hit's active frames = the next hit of a string / a cancel. With the move-list
    // window known this is exact; otherwise require a few non-active frames in between (multi-part hitboxes).
    // The game starts a new animation for every new move (string follow-up, cancel, special); extra hitboxes of
    // one multi-hit move appear inside the same animation. So the animation clock going backwards is the move
    // boundary - not the appearance of a hitbox.
    bool clockOk = ps.animT >= 0.f && m.prevClock >= 0.f;
    if (ps.animT >= 0.f && m.inMove) m.clockSeen = true;
    if (clockOk && m.inMove && m.seenActive && !m.clockReset && ps.animT + 0.5f < m.prevClock) { m.clockReset = true; m.resetAt = m.moveFrames; }
    if (m.inMove && m.seenActive && newObj && attackFlag) {
        bool split;
        if (m.clockSeen) { split = m.clockReset; if (!split) m.multiHit = true; }
        else split = m.segWindowEnd > 0 ? (m.moveFrames >= m.segWindowEnd) : (m.sinceActive >= 3);
        if (split) {
            int carry = 0;   // frames already spent in the new animation before its hitbox showed up
            if (m.clockReset && m.resetAt >= m.lastActive && m.resetAt <= m.moveFrames) { carry = m.moveFrames - m.resetAt; m.moveFrames = m.resetAt; }
            // the cancel happened when the animation switched, not when the next hitbox appeared (checked on Batman 2 xx
            // Anti Air Grapple on block: next move's start-up 15 - cancel advantage 11 = the 4 free frames measured)
            if (!m.canceled) { m.canceled = true; m.cancelFrom = m.moveId; m.cancelFrame = m.moveFrames; }
            FinalizeMove(idx, m, true);
            MarkMoveStart(m, carry, true);
            bool newMove = ps.moveId != m.moveId;   // canceled / chained into a different move (jump-in -> string, normal -> special)
            m.seenActive = false; m.hitThisMove = false; m.contactThisMove = false;
            m.moveFrames = m.activeFrames = m.recoveryFrames = m.startupFrames = 0;
            m.moveFrames = carry;
            m.prevSpec = m.segSpec; m.prevSpecStart = m.segSpecStart; m.prevSpecEnd = m.segSpecEnd;
            m.clockReset = false; m.multiHit = false; m.segSpec = 0; m.clockActive = 0; m.clockCounted = -1.f; m.clockClosed = false; m.clockT0 = ps.animT; m.clkTrace.clear();
            m.moveId = ps.moveId;
            m.stretch.Next();
            m.segWindowEnd = -1;
            m.sinceActive = 0;
            m.segIndex++;
            if (newMove) {
                // a fresh move, not the next hit of the same string
                m.pressAtStart = ibuf::PressSeq();
                m.segIndex = 0;
            }
        }
    }

    // getting hit / blocking (0x4000: 0x46xx hit, 0x4Axx/0x4Bxx block, 0x62xx knockdown) always ends own move
    bool beingHit = (ps.stateFlags & 0x4000) != 0 && !attackFlag;
    if (beingHit && m.inMove) {
        m.inMove = false;
        FinalizeMove(idx, m, false);
        m.stretch.Begin();
        m.segWindowEnd = -1;
    }
    FState f;
    if (beingHit) f = (ps.stateFlags & 0x800) ? FState::Blockstun : FState::Hitstun;
    else if (anyActive) f = FState::Active;
    else if (ps.stateFlags == 0 && !m.inKnockdown) f = FState::Idle;
    else if (ps.stateFlags == 0) f = FState::Hitstun;
    else if (attackFlag) f = (m.inMove && m.seenActive) ? FState::Recovery : FState::Startup;
    else if (m.inMove) f = FState::Recovery;   // e.g. landing after an attack
    else if (ps.stateFlags & 0x800) f = FState::Blockstun;
    else f = FState::Hitstun;   // hitstun / other busy states (jump, dash, ...)
    g_prevMelee[idx] = ps.melee ? ps.meleeState : -1;
    g_prevMeleePtr[idx] = ps.melee;
    s.fstate = f;
    s.attackActive = f == FState::Active;

    bool attacking = f == FState::Startup || f == FState::Active || f == FState::Recovery;
    if (attacking) {
        if (!m.inMove) {
            m.inMove = true; m.seenActive = false; m.hitThisMove = false; m.contactThisMove = false;
            m.moveFrames = m.activeFrames = m.recoveryFrames = m.startupFrames = 0;
            m.clockSeen = ps.animT >= 0.f; m.clockReset = false; m.multiHit = false; m.segSpec = 0; m.clockActive = 0; m.clockCounted = -1.f; m.clockClosed = false;
            m.prevSpec = 0;
            m.clockT0 = ps.animT; { char fb[32]; snprintf(fb, sizeof(fb), "f%llu ", (unsigned long long)g_traceTick); m.clkTrace = fb; }
            m.moveId = ps.moveId;
            m.attacked = true;
            MarkMoveStart(m, 0, false);
            if (g_cfg.verboseLog) Log("mstart: P%d @%llu", idx + 1, (unsigned long long)g_game.logicalFrame);   // with "mfree" / "defender free @": how late a move started
            m.sinceActive = 0;
            m.pressAtStart = ibuf::PressSeq();
            m.segIndex = 0;
            m.stretch.Begin();
            m.segWindowEnd = -1;
        }
        if (attackFlag && !m.seenActive) {   // (a projectile that is still out while its owner is free says nothing about a move)
            m.stretch.Frame(false, ps.move);
            m.segWindowEnd = WindowEnd(m.stretch.move);
        }
        m.moveFrames++;
        if (m.clkTrace.size() < 700) { char tb[24]; snprintf(tb, sizeof(tb), "%.2f%c ", ps.animT, f == FState::Active ? 'A' : f == FState::Startup ? 's' : 'r'); m.clkTrace += tb; }
        // exact active frames of a melee attack: frames its animation clock spends inside the attack's window.
        // Unlike the hitbox itself this is not cut short when the attack connects.
        // (not the previous hit's attack, which can still be alive for a frame after a string continues)
        bool sameAsPrev = ps.specMelee == m.prevSpec && ps.specStart == m.prevSpecStart && ps.specEnd == m.prevSpecEnd;
        if (!m.segSpec && ps.specMelee && !sameAsPrev) { m.segSpec = ps.specMelee; m.segSpecStart = ps.specStart; m.segSpecEnd = ps.specEnd; m.clockActive = 0; m.clockCounted = -1.f; m.clockClosed = false; }
        // Same test as the game (window is [start, end) with a 1e-4 tolerance). Once the clock has passed the end, or has
        // restarted for the recovery animation, the window is over: a restarted clock must not be counted against it again.
        if (m.segSpec && !m.clockClosed && ps.animT >= 0.f && m.segSpecEnd < 99999.f) {
            if (ps.animT >= m.segSpecEnd - 1e-4f || (m.clockCounted >= 0.f && ps.animT + 0.5f < m.clockCounted)) m.clockClosed = true;
            // hit-freeze in the air is slow motion (the clock creeps ~0.006 a frame): those are not new animation frames
            else if (ps.animT > m.clockCounted + 0.25f && ps.animT >= m.segSpecStart - 1e-4f) { m.clockActive++; m.clockCounted = ps.animT; }
        }
        if (f == FState::Active) {
            if (!m.seenActive) {
                m.startupFrames = m.moveFrames;
                m.firstActive = m.moveFrames;
                if (attackFlag) m.moveId = ps.moveId;   // what came out, if something else was cancelled into it
                // show the official data right away instead of when the move has fully recovered
                m.cur = MoveStats();
                m.cur.valid = true;
                m.cur.startup = m.startupFrames;
                ApplyList(m.cur, m.stretch.move, false, true);
                NameSeg(m, m.cur.name);
            }
            m.seenActive = true;
            m.activeFrames++;
            m.lastActive = m.moveFrames;
            m.sinceActive = 0;
            if (ps.contactNew) m.contactThisMove = true;
            if (OtherHit(idx)) m.hitThisMove = true;
        } else if (f == FState::Recovery && m.seenActive) {
            if (OtherHit(idx) && m.recoveryFrames < 2) m.hitThisMove = true;
            m.recoveryFrames++;
            m.sinceActive++;
        }
    } else if (m.inMove) {
        m.inMove = false;
        FinalizeMove(idx, m, false);
        m.stretch.Begin();
        m.segWindowEnd = -1;
    }
    // free to act = the fighter's own state is neutral, even while a lingering projectile / trap of theirs is
    // still active (Swamp Thing's log, Deadshot's turret ...)
    m.prevClock = ps.animT;
    bool act = f == FState::Idle || (ps.stateFlags == 0 && !m.inKnockdown && !beingHit);
    if (act && !m.wasActionable) m.actionableSince = kdForceIdleNow ? g_game.logicalFrame - 5 : g_game.logicalFrame;
    if (act && !m.wasActionable && g_cfg.verboseLog) Log("mfree: P%d @%llu", idx + 1, (unsigned long long)g_game.logicalFrame);
    m.wasActionable = act;
    m.history.push_back(f);
    while (m.history.size() > kHistory) m.history.pop_front();
    if (ps.contactNew && attackFlag) m.pendFlags |= fc::kContact;
    StageCell(m, f, ps.stateFlags);
}

// The game's frame counter starts again with every fight. The moves, bars and numbers of the last one are not about these fighters.
static void NewFight() {
    for (int i = 0; i < 2; ++i) {
        g_game.meter[i] = PlayerMeter(); g_game.p[i] = PlayerSample();
        g_ep[i] = Episode(); g_needContact[i] = false; g_flagLog[i].clear();
        g_prevMelee[i] = -1; g_prevMeleePtr[i] = 0;
    }
    g_bothIdle = 0;
    g_game.cellsHeld = g_game.cellsCut = false;
}
static bool GameTickIJ2() {
    if (!ij2::Ready() || g_cfg.demo) return false;
    // every simulated frame, even when the game renders slower than it simulates
    for (ij2::Snapshot& sn : ij2::TakeFrames()) {
        if (sn.frame == g_lastIJ2Tick) continue;
        if (sn.frame < g_lastIJ2Tick) NewFight();
        g_lastIJ2Tick = sn.frame;
        g_traceTick = sn.frame;
        if (!sn.p[0].valid && !sn.p[1].valid) continue;
        g_game.logicalFrame++;
        bool other = false;
        for (int i = 0; i < 2; ++i)
            if (sn.p[i].charKey && sn.p[i].charKey != g_charKey[i]) { g_charKey[i] = sn.p[i].charKey; other = true; }
        if (other) movelist::RequestScan();
        ClassifyIJ2(0, sn.p[0]);
        ClassifyIJ2(1, sn.p[1]);
        CommitCells();
        UpdateAdvantage();
    }
    return true;
}

void GameTick() {
    if (GameTickIJ2()) return;
    g_game.demoMode = g_cfg.demo;
    mem::EvalCtx ctx;
    if (g_cfg.p1) ctx.p1 = g_cfg.p1->Eval(ctx);
    if (g_cfg.p2) ctx.p2 = g_cfg.p2->Eval(ctx);

    // practice-only lock
    g_game.locked = false;
    if (g_cfg.modeCheck) {
        int mode = 0;
        uintptr_t a = g_cfg.modeCheck->Eval(ctx);
        if (!a || !mem::Read(a, mode) || mode != g_cfg.modeValue) {
            g_game.locked = true;
            g_game.lockReason = "Overlay locked: not in the configured game mode (Practice).";
        }
    }

    // Decide whether a new gameplay frame happened.
    bool newFrame = false;
    static int lastCounter = INT32_MIN;
    static LARGE_INTEGER freq{}, last{};
    if (!freq.QuadPart) { QueryPerformanceFrequency(&freq); QueryPerformanceCounter(&last); }

    int counter = 0;
    bool haveCounter = false;
    if (g_cfg.frameCounter && !g_game.demoMode) {
        uintptr_t a = g_cfg.frameCounter->Eval(ctx);
        haveCounter = a && mem::Read(a, counter);
    }
    bool stepping = g_game.paused && g_game.stepPending > 0;
    if (haveCounter) {
        // Exact: the game's own counter moved.
        if (counter != lastCounter) { newFrame = lastCounter != INT32_MIN; lastCounter = counter; }
        if (newFrame && stepping) g_game.stepPending--;
    } else {
        // Fallback: fixed 60 Hz clock (IJ2 simulates at 60 Hz). Drifts with slow-motion.
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double dt = double(now.QuadPart - last.QuadPart) / double(freq.QuadPart);
        if (g_game.paused) {
            last = now;
            if (stepping) { newFrame = true; g_game.stepPending--; }
        } else if (dt >= 1.0 / 60.0) {
            newFrame = true;
            last = now;
        }
    }

    // Pause / step through the game-speed float: hold it at 0 while paused,
    // let it run at the saved speed while a step is pending.
    if (g_cfg.gameSpeed && !g_game.demoMode && g_game.paused) {
        uintptr_t a = g_cfg.gameSpeed->Eval(ctx);
        if (a) mem::Write(a, g_game.stepPending > 0 || stepping ? g_game.savedSpeed : 0.0f);
    }

    if (!newFrame) return;
    g_game.logicalFrame++;

    if (g_game.demoMode) { DemoSample(); return; }

    SamplePlayer(0, ctx);
    SamplePlayer(1, ctx);
    Classify(0);
    Classify(1);
    CommitCells();
    UpdateAdvantage();
}

void GameTogglePause() {
    if (!g_cfg.gameSpeed) { g_game.paused = !g_game.paused; return; } // meter-only pause
    mem::EvalCtx ctx;
    if (g_cfg.p1) ctx.p1 = g_cfg.p1->Eval(ctx);
    if (g_cfg.p2) ctx.p2 = g_cfg.p2->Eval(ctx);
    uintptr_t a = g_cfg.gameSpeed->Eval(ctx);
    if (!a) return;
    if (!g_game.paused) {
        float cur = 1.f;
        if (mem::Read(a, cur) && cur > 0.f) g_game.savedSpeed = cur;
        g_game.paused = true;
    } else {
        g_game.paused = false;
        g_game.stepPending = 0;
        mem::Write(a, g_game.savedSpeed);
    }
}

void GameStep() {
    if (!g_game.paused) GameTogglePause();
    g_game.stepPending = 1;
}
