#include "framecells.h"

namespace fc {

static bool IsAttack(Kind k) { return k == Kind::Startup || k == Kind::Active || k == Kind::Recovery; }
static bool IsStun(Kind k) { return k == Kind::HitStun || k == Kind::BlockStun; }

Kind Next(Tracker& t, Kind base, uint32_t flags, int& rewriteBack) {
    rewriteBack = 0;
    if (base != Kind::None && (flags & 0x10000)) {   // 0x14201: both fighters while a super's cinematic plays
        t = Tracker();
        return Kind::Cine;
    }
    if (base == Kind::None || IsAttack(base) || base == Kind::BlockStun) {   // attacking (wake-up attack included) or blocking: no knockdown
        t = Tracker();
        return base;
    }
    if ((flags & 0xC) == 0xC) {   // 0x460D: lying on the ground
        t.phase = 1;
        t.zeroRun = 0;
        return Kind::Down;
    }
    if (flags == 0) {
        if (base != Kind::Idle) { t = Tracker(); return base; }   // no flags known (generic path): keep the meter's state
        // between the ground and the get-up the flags read 0 for a few frames: decided when the get-up starts
        if (t.phase == 1 && t.zeroRun < 3) { ++t.zeroRun; return Kind::Idle; }
        t = Tracker();
        return Kind::Idle;
    }
    const bool freshHit = (flags & 0x4400) == 0x4400;   // 0x46xx: a new hit reaction
    if (t.phase != 0 && !freshHit) {                    // 0x6202, 0x2003 ...: getting up
        if (t.phase == 1) rewriteBack = t.zeroRun;
        t.phase = 2;
        t.zeroRun = 0;
        return Kind::GetUp;
    }
    t = Tracker();
    if (base == Kind::HitStun) return (flags & 0x4000) ? Kind::HitStun : Kind::Busy;   // without 0x4000: jump, dash, landing ...
    return base;
}

std::vector<Run> Runs(const Cell* cells, int n) {
    std::vector<Run> r;
    for (int i = 0; i < n; ++i) {
        if (r.empty() || r.back().kind != cells[i].kind || (cells[i].flags & kMoveStart)) {
            Run x;
            x.first = i; x.count = 1; x.kind = cells[i].kind;
            r.push_back(x);
        } else {
            ++r.back().count;
        }
    }
    for (size_t i = 1; i + 1 < r.size(); ++i)
        r[i].gap = r[i].kind == Kind::Idle && IsStun(r[i - 1].kind) && IsStun(r[i + 1].kind);
    return r;
}

const char* Label(Kind k) {
    switch (k) {
    case Kind::Idle: return "FREE";
    case Kind::Startup: return "START-UP";
    case Kind::Active: return "ACTIVE";
    case Kind::Recovery: return "RECOVERY";
    case Kind::HitStun: return "HIT STUN";
    case Kind::BlockStun: return "BLOCK STUN";
    case Kind::Down: return "KNOCKDOWN";
    case Kind::GetUp: return "GET-UP";
    case Kind::Busy: return "MOVEMENT";
    case Kind::Cine: return "CINEMATIC";
    default: return "";
    }
}

}   // namespace fc
