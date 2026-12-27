// IJ2FrameLab - see recmix.h
#include "recmix.h"
#include "framecells.h"
#include <cstdio>
#include <cstdlib>

namespace rmix {

uint32_t Plain(uint32_t w) {
    uint32_t r = w & kKeep;
    if (w & kUL) r |= kUp | kLeft;
    if (w & kUR) r |= kUp | kRight;
    if (w & kDL) r |= kDown | kLeft;
    if (w & kDR) r |= kDown | kRight;
    return r;
}

uint32_t Mirror(uint32_t w) {
    uint32_t r = w & ~(kLeft | kRight);
    if (w & kLeft) r |= kRight;
    if (w & kRight) r |= kLeft;
    return r;
}

uint32_t Dir8(uint32_t w) {
    uint32_t d = w & kDirs;
    if ((d & (kLeft | kRight)) == (kLeft | kRight)) d &= ~(kLeft | kRight);
    if ((d & (kUp | kDown)) == (kUp | kDown)) d &= ~(kUp | kDown);
    switch (d) {
    case kUp | kLeft: return kUL;
    case kUp | kRight: return kUR;
    case kDown | kLeft: return kDL;
    case kDown | kRight: return kDR;
    default: return d;
    }
}

void Trim(Words& w) {
    size_t b = 0, e = w.size();
    while (b < e && !w[b]) ++b;
    while (e > b && !w[e - 1]) --e;
    w.erase(w.begin() + e, w.end());
    w.erase(w.begin(), w.begin() + b);
}

int LeadIn(const Words& w) {
    for (int i = 0; i < (int)w.size() && i <= kMaxLead; ++i) {
        if (w[i] & ~kDirs) return i;
        if (w[i] & kUp) return 0;
    }
    return 0;
}

std::vector<LeadPress> LeadPresses(const Words& w) {
    std::vector<LeadPress> r;
    const int n = LeadIn(w);
    uint32_t prev = 0;
    for (int i = 0; i < n; ++i) {
        const uint32_t d = Dir8(w[i]);
        if (d && d != prev) r.push_back({n - i, d});
        prev = d;
    }
    return r;
}

// ---- what a recording does
namespace {
constexpr uint32_t kX = 0x40, kY = 0x10, kA = 0x20, kB = 0x80, kLB = 0x1000, kRB = 0x2000, kLT = 0x4000, kRT = 0x8000;
constexpr int kString = 30;       // presses this close together belong to one string
constexpr int kAir = 45;          // an attack this soon after pressing up is done in the air
struct Press { int frame = 0; std::string name; bool joins = false; };   // joins: continues the string of the press before it

bool IsMotion(const std::string& m) {
    for (const char* k : {"DBF", "DFB", "DB", "DF", "BF", "DD", "DU"}) if (m == k) return true;
    return false;
}

std::vector<Press> Presses(const Words& w) {
    std::vector<Press> r;
    struct Dir { int frame; char c; };
    std::vector<Dir> dirs;        // straight directions as they are pressed since the last attack
    uint32_t prev = 0, prevDir = 0, heldSince = 0;   // heldSince: the direction of the last attack while it stays held
    int up = -1000;
    for (int i = 0; i < (int)w.size(); ++i) {
        const uint32_t dir = Dir8(w[i]), edge = w[i] & ~prev & ~kDirs;
        if (dir != prevDir) {
            heldSince = 0;
            const char c = dir == kDown ? 'D' : dir == kLeft ? 'B' : dir == kRight ? 'F' : dir == kUp ? 'U' : 0;
            if (c) dirs.push_back({i, c});
        }
        if (w[i] & kUp) up = i;
        prev = w[i]; prevDir = dir;
        if (!edge) continue;

        Press p;
        p.frame = i;
        bool plain = false;       // a normal attack: the only kind that is written "1,1"
        if ((w[i] & (kLT | kRT)) == (kLT | kRT)) p.name = "SUPER";
        else if ((edge & kLB) || (edge & (kX | kA)) == (kX | kA)) p.name = "THROW";
        else if (edge & (kX | kY | kA | kB)) {
            for (auto& b : {std::make_pair(kX, "1"), std::make_pair(kY, "2"), std::make_pair(kA, "3"), std::make_pair(kB, "4")})
                if (edge & b.first) p.name += (p.name.empty() ? "" : "+") + std::string(b.second);
            std::string motion;
            for (int k = (int)dirs.size() - 1, at = i; k >= 0 && at - dirs[k].frame <= kMaxLead && motion.size() < 3; --k) { motion = dirs[k].c + motion; at = dirs[k].frame; }
            while (!motion.empty() && !IsMotion(motion)) motion.erase(0, 1);
            if (i - up <= kAir) { p.name = "J" + p.name; up = -1000; }
            else if (!motion.empty()) p.name = motion + p.name;
            else {
                plain = true;
                p.joins = !r.empty() && r.back().joins && i - r.back().frame <= kString;
                if (dir && !(p.joins && dir == heldSince)) p.name = (w[i] & kDown ? "D" : dir == kLeft ? "B" : "F") + p.name;
            }
            heldSince = dir;
        } else if ((edge & kRT) && !r.empty() && i - r.back().frame <= kAir) { r.back().name += " MB"; continue; }
        else if (edge & kRT) p.name = "METER BURN";
        else if (edge & kRB) p.name = "INTERACT";
        else continue;            // LT alone
        dirs.clear();
        // while collecting, `joins` says whether the next press may continue this one
        if (p.joins) { r.back().name += "," + p.name; r.back().frame = i; }
        else { p.joins = plain; r.push_back(p); }
    }
    return r;
}

std::string Movement(const Words& w) {
    int f = 0, b = 0, d = 0, prev = 0, lastF = -100, lastB = -100;
    for (int i = 0; i < (int)w.size(); ++i) {
        const uint32_t dir = Dir8(w[i]);
        if (w[i] & kUp) return "JUMP";
        if (dir == kRight) { ++f; if (prev != (int)dir) { if (i - lastF <= kMaxLead) return "DASH IN"; lastF = i; } }
        if (dir == kLeft) { ++b; if (prev != (int)dir) { if (i - lastB <= kMaxLead) return "DASH BACK"; lastB = i; } }
        if (w[i] & kDown) ++d;
        prev = (int)dir;
    }
    return d >= f && d >= b ? "DUCK" : f >= b ? "WALK IN" : "WALK BACK";
}
}

std::string Describe(const Words& w, const std::vector<Seen>& seen) {
    const std::vector<Press> in = Presses(w);
    std::vector<std::string> parts;
    for (auto& s : seen) {
        const Press* by = nullptr;                       // the press that made it
        for (auto& p : in) if (p.frame <= s.frame) by = &p;
        std::string n = by && by->name == "THROW" ? by->name : s.name;   // the game's name for a throw is that of its animation
        if (n.empty() && by) n = by->name;
        if (n.empty()) continue;
        if (!parts.empty() && n.compare(0, parts.back().size() + 1, parts.back() + ",") == 0) parts.back() = n;   // "1" goes on as "1,1"
        else parts.push_back(n);
    }
    if (parts.empty()) for (auto& p : in) parts.push_back(p.name);
    if (parts.empty()) return w.empty() ? "" : Movement(w);
    std::string o = parts[0];
    size_t fits = 0;                                     // as far as "> ..." still goes behind it
    for (size_t i = 1; i <= parts.size(); ++i) {
        if (o.size() + 6 <= kMaxLabel) fits = o.size();
        if (i < parts.size()) o += " > " + parts[i];
    }
    if (o.size() <= kMaxLabel) return o;
    return fits ? o.substr(0, fits) + " > ..." : o.substr(0, kMaxLabel - 3) + "...";
}

int Weight(Chance c) { return c == Chance::Rare ? 1 : c == Chance::Often ? 6 : 3; }

std::string FormatLine(const Stored& s) {
    char b[48];
    snprintf(b, sizeof(b), " %d %d", s.slot, (s.mix ? 1 : 0) + 2 * (int)s.chance);
    std::string out = s.who + b;
    if (!s.label.empty()) {
        out += " =";
        for (char c : s.label) if (c > 0x20 && c < 0x7F) out += c; else if (c == ' ') out += '_';
    }
    for (size_t i = 0; i < s.words.size();) {
        size_t j = i;
        while (j < s.words.size() && s.words[j] == s.words[i]) ++j;
        snprintf(b, sizeof(b), " %X*%u", s.words[i], (unsigned)(j - i));
        out += b;
        i = j;
    }
    return out;
}

static bool Number(const std::string& t, int base, unsigned long max, unsigned long& v) {
    if (t.empty() || t.size() > 8) return false;
    for (char c : t) {
        const bool dec = c >= '0' && c <= '9', hex = (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f');
        if (!dec && !(base == 16 && hex)) return false;
    }
    v = strtoul(t.c_str(), nullptr, base);
    return v <= max;
}

bool ParseLine(const std::string& line, Stored& out) {
    std::vector<std::string> t;
    std::string cur;
    for (char c : line) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { if (!cur.empty()) t.push_back(cur); cur.clear(); }
        else cur += c;
    }
    if (!cur.empty()) t.push_back(cur);
    if (t.size() < 4 || t[0][0] == '#') return false;
    Stored s;
    unsigned long v = 0;
    s.who = t[0];
    if (!Number(t[1], 10, kSlots - 1, v)) return false;
    s.slot = (int)v;
    if (!Number(t[2], 10, 5, v)) return false;
    s.mix = v & 1;
    s.chance = (Chance)(v >> 1);
    size_t i = 3;
    if (t[i][0] == '=') {
        s.label = t[i++].substr(1);
        for (char& c : s.label) if (c == '_') c = ' ';
    }
    uint32_t any = 0;
    for (; i < t.size(); ++i) {
        const size_t star = t[i].find('*');
        unsigned long w = 0, n = 0;
        if (star == std::string::npos || !Number(t[i].substr(0, star), 16, 0xFFFF, w) || !Number(t[i].substr(star + 1), 10, kMaxFrames, n)) return false;
        if (n == 0 || (w & ~(unsigned long)kKeep) || s.words.size() + n > (size_t)kMaxFrames) return false;
        s.words.insert(s.words.end(), n, (uint32_t)w);
        any |= (uint32_t)w;
    }
    if (!any) return false;
    out = std::move(s);
    return true;
}

void Recorder::Arm() { m_state = State::Release; m_words.clear(); }

Recorder::Result Recorder::Step(uint32_t word, bool facing) {
    if (m_state == State::Off) return Result::None;
    const bool start = (word & kStart) != 0;
    uint32_t w = Plain(word);
    if (m_state == State::Release) {
        if (!w && !start && !(word & kClicks)) m_state = State::Armed;   // pressing the stick in moves it a little
        return Result::None;
    }
    if (m_state == State::Armed) {
        if (start) { m_state = State::Off; return Result::Cancelled; }
        if (!w) return Result::None;
        m_state = State::Recording;
    }
    if (!start) {
        m_words.push_back(facing ? w : Mirror(w));
        if ((int)m_words.size() < kMaxFrames) return Result::None;
    }
    m_state = State::Off;
    Trim(m_words);
    return Result::Saved;
}

Recorder::Result Recorder::Finish() {
    const State was = m_state;
    m_state = State::Off;
    if (was == State::Off) return Result::None;
    if (was != State::Recording) return Result::Cancelled;
    Trim(m_words);
    return Result::Saved;
}

Dummy DummyState::Step(uint32_t f) {
    if (fc::OnGround(f)) { m_down = true; m_up = false; m_zero = 0; return Dummy::Down; }
    if (f == 0) {
        if (m_down && m_zero < 3) { ++m_zero; return Dummy::Down; }
        m_down = m_up = false;
        return Dummy::Free;
    }
    if ((f & 0x4400) == 0x4400) { m_down = m_up = false; return Dummy::Hit; }
    if ((f & 0x4800) == 0x4800) { m_down = m_up = false; return Dummy::Block; }
    if (m_down) { m_down = false; m_up = true; }
    return m_up ? Dummy::GetUp : Dummy::Busy;
}

uint32_t Director::Next(uint32_t n) {
    m_rng ^= m_rng << 13; m_rng ^= m_rng >> 17; m_rng ^= m_rng << 5;
    return n ? (m_rng >> 8) % n : 0;
}

int Director::Pick(const Cfg& c) {
    int sum = 0;
    for (int w : c.weight) sum += w;
    int at = (int)Next((uint32_t)sum);
    for (int i = 0; i < kSlots; ++i) if ((at -= c.weight[i]) < 0) return i;
    return -1;
}

int Director::Step(const Cfg& c, Dummy d) {
    const Dummy prev = m_prev;
    m_prev = d;
    int sum = 0;
    for (int w : c.weight) sum += w;
    if (!c.on || !sum) { m_wait = -1; return -1; }
    if (c.when != When::Loop) {
        const Dummy after = c.when == When::WakeUp ? Dummy::Down : c.when == When::AfterBlock ? Dummy::Block : Dummy::Hit;
        return prev == after && (d == Dummy::Free || d == Dummy::Busy || d == Dummy::GetUp) ? Pick(c) : -1;
    }
    if (d != Dummy::Free) return -1;
    if (m_wait < 0) m_wait = c.gap == Gap::None ? 0 : c.gap == Gap::Short ? 30 : c.gap == Gap::Long ? 120 : 15 + (int)Next(136);
    if (m_wait > 0) { --m_wait; return -1; }
    m_wait = -1;
    return Pick(c);
}

Act PressRecord(const PadState& s) {
    if (s.armed || s.recording) return Act::End;
    return s.firstEmpty < 0 ? Act::Full : Act::Record;
}
Act PressPlay(const PadState& s) {
    if (s.recording) return Act::EndAndPlay;
    if (s.armed) return Act::End;
    if (s.on || s.playing) return Act::Stop;
    return s.ready > 0 ? Act::Play : Act::Empty;
}

}
