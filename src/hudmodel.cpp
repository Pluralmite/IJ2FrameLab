#include "hudmodel.h"
#include <algorithm>
#include <cstdio>

namespace hudm {

// ---- place
const float kBarX[2][2] = {{118.f, 900.f}, {1022.f, 1804.f}};
Fit FitScreen(float sw, float sh) {
    Fit f;
    f.s = std::min(sw / 1920.f, sh / 1080.f);
    f.ox = (sw - 1920.f * f.s) * 0.5f;
    f.oy = (sh - 1080.f * f.s) * 0.5f;
    return f;
}
float BarY(int player, float x) {
    const float slope = 37.f / 782.f;
    return player == 0 ? 47.f + (x - kBarX[0][0]) * slope : 84.f - (x - kBarX[1][0]) * slope;
}

// ---- the timeline
// up to 120 frames at full width; a longer exchange (up to 240 frames) at half width so it still fits whole. The free
// frames both fighters end on do not count: they may run off the end
Timeline TimelineFor(const PlayerMeter& a, const PlayerMeter& b) {
    const size_t n = std::min(a.cells.size(), b.cells.size());
    size_t tail = 0;
    while (tail < n && a.cells[n - 1 - tail].kind == fc::Kind::Idle && b.cells[n - 1 - tail].kind == fc::Kind::Idle) ++tail;
    Timeline t;
    t.dense = n > 120 && n - tail > 112;
    t.cells = t.dense ? 240 : 120;
    t.shown = (int)std::min(n, (size_t)t.cells);
    return t;
}
bool Attacked(const PlayerMeter& m, int shown) {
    for (int i = 0; i < shown && i < (int)m.cells.size(); ++i) {
        const fc::Kind k = m.cells[i].kind;
        if (k == fc::Kind::Startup || k == fc::Kind::Active || k == fc::Kind::Recovery) return true;
    }
    return false;
}

std::string ScreenName(const std::string& name) {
    bool lower = false;
    for (char c : name) lower = lower || (c >= 'a' && c <= 'z');
    if (!lower) return name;
    size_t i = name.find('_');
    i = i != std::string::npos && i <= 4 ? i + 1 : 0;                 // the character's prefix
    if (name.compare(i, 7, "Gimmick") == 0 && name.size() > i + 7) i += 7;
    std::string o;
    for (; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '_' || c == ' ') { if (!o.empty() && o.back() != ' ') o += ' '; continue; }
        const bool up = c >= 'A' && c <= 'Z', wasLower = i > 0 && name[i - 1] >= 'a' && name[i - 1] <= 'z', nextLower = i + 1 < name.size() && name[i + 1] >= 'a' && name[i + 1] <= 'z';
        if (up && !o.empty() && o.back() != ' ' && (wasLower || nextLower)) o += ' ';
        o += c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
    }
    return o;
}

// ---- numbers
MoveStats Shown(const PlayerMeter& m) {
    if (!(m.inMove && m.seenActive)) return m.last;
    MoveStats s = m.cur;
    s.valid = true;
    s.startup = m.startupFrames;
    s.active = m.lastActive - m.firstActive + 1;
    s.recovery = m.moveFrames - m.lastActive;
    s.total = m.moveFrames;
    s.offMismatch = false;
    return s;
}
static std::string Int(int v) { return std::to_string(v); }
static std::string Signed(int v) { char b[16]; snprintf(b, sizeof(b), "%+d", v); return b; }
static Tone ToneOf(int adv) { return adv > 0 ? Tone::Good : adv < 0 ? Tone::Bad : Tone::Plain; }

Numbers NumbersFor(const PlayerMeter& m) {
    Numbers n;
    for (std::string& s : n.v) s = "-";
    const MoveStats ms = Shown(m);
    if (m.inMove && !m.seenActive) {
        n.v[StartUp] = n.v[Total] = Int(m.moveFrames);
        n.tone[StartUp] = Tone::Live;
    } else if (ms.valid) {
        n.v[StartUp] = Int(ms.startup - 1);
        n.v[Active] = ms.hitOn > 0 ? Int(ms.hitOn) + "/" + Int(ms.active) : Int(ms.active);   // on hit: the active frame it connected on
        n.v[Recovery] = Int(ms.recovery + 1);
        n.v[Total] = Int(ms.total);
    }
    if (m.liveCell == 0) { n.v[OnHit] = Signed(m.liveAdv); n.tone[OnHit] = Tone::Live; }
    else if (m.hitValid && m.liveCell != 1) { n.v[OnHit] = Signed(m.hitAdv) + (m.hitKD ? " KD" : ""); n.tone[OnHit] = ToneOf(m.hitAdv); }
    if (m.liveCell == 1) { n.v[OnBlock] = Signed(m.liveAdv); n.tone[OnBlock] = Tone::Live; }
    else if (m.blockValid && m.liveCell != 0) { n.v[OnBlock] = Signed(m.blockAdv); n.tone[OnBlock] = ToneOf(m.blockAdv); }
    if (m.cancelValid) { n.v[Cancel] = Signed(m.cancelAdv); n.tone[Cancel] = ToneOf(m.cancelAdv); }
    else if (m.cancelUnknown) { n.v[Cancel] = "?"; n.tone[Cancel] = Tone::Dim; }
    n.list = ms.valid && ms.off;
    if (n.list) {
        n.differs = ms.offMismatch;
        n.l[StartUp] = Int(ms.offStartup); n.l[Active] = Int(ms.offActive); n.l[Recovery] = Int(ms.offRecovery);
        n.l[OnHit] = Signed(ms.offHit); n.l[OnBlock] = Signed(ms.offBlock);
        n.l[Cancel] = ms.offCancel ? Signed(ms.offCancel) : "N/A";
    }
    return n;
}

// ---- advantage
static int LiveAttacker(const GameState& g) {
    for (int p = 0; p < 2; ++p) if (g.meter[p].liveCell >= 0) return p;
    return -1;
}
static bool ReportedHere(const GameState& g) {   // the last reported advantage is from the exchange on the timeline
    const std::deque<fc::Cell>& c = g.meter[0].cells;
    return g.adv.seq != 0 && !c.empty() && g.adv.frame >= c.front().frame;
}
Lead LeadFor(const GameState& g, int shown) {
    Lead l;
    const std::deque<fc::Cell>& c = g.meter[0].cells;
    if (shown <= 0 || c.empty()) return l;
    const int64_t f0 = c.front().frame;
    int64_t from;
    int n, row;
    const int at = LiveAttacker(g);
    if (at >= 0) {
        n = g.meter[at].liveAdv; row = 1 - at;
        from = (int64_t)c.back().frame + 1 - n;
        l.live = true;
    } else {
        if (!ReportedHere(g) || g.adv.value == 0) return l;
        const int v = g.adv.value;
        n = v > 0 ? v : -v;
        row = v > 0 ? 1 - g.adv.attacker : g.adv.attacker;
        from = (int64_t)g.adv.attackerFree + (v > 0 ? 0 : v);
    }
    int64_t a = from - f0, b = a + n;
    a = std::max<int64_t>(a, 0); b = std::min<int64_t>(b, shown);
    if (b <= a) { l.live = false; return l; }
    l.row = row; l.first = (int)a; l.count = (int)(b - a);
    return l;
}
Centre CentreFor(const GameState& g, int shown) {
    Centre c;
    if (shown <= 0) return c;
    const int at = LiveAttacker(g);
    if (at >= 0) {
        const PlayerMeter& m = g.meter[at];
        c.show = c.live = true; c.value = m.liveAdv; c.blocked = m.liveCell == 1; c.kd = m.liveKD;
    } else if (ReportedHere(g)) {
        c.show = true; c.value = g.adv.value; c.blocked = g.adv.blocked; c.kd = g.adv.kd;
    } else return c;
    const int a = at >= 0 ? at : g.adv.attacker;
    c.first = c.value > 0 ? a : c.value < 0 ? 1 - a : -1;
    return c;
}

}   // namespace hudm
