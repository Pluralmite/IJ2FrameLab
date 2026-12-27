// The move list's records and names - the part that needs no Windows (host tests: tests/movename_test.cpp).
#include "movelist.h"
#include <cstring>
#include <cctype>

namespace movelist {

const char* TypeName(int t) {
    switch (t) { case 1: return "High"; case 2: return "Mid"; case 3: return "Low"; case 5: return "Throw"; case 6: return "Overhead"; case 7: return "Utility"; default: return "?"; }
}

// One entry as it lies in the character's script data, 26 of its dwords from the name pointer on:
//   0 char* name   2 = 1   3 = 1|2 (2: has an input line)   4-6 = 0   7, 8 = 0|1   9 a small count   10 id of the ability it
//   belongs to, or 0   11 = 0   12 another such id   13 = 0
//   14 type  15 damage(f)  16 block damage(f)  17 startup  18 active  19 recovery  20 block adv  21 hit adv  22 cancel
//   23, 24 = 0   25 category
// Checked against the scripts of all 41 characters: 3756 entries, no exception.
bool ParseRecord(const int32_t* r, Entry& e) {
    if (r[2] != 1 || (r[3] != 1 && r[3] != 2) || r[4] || r[5] || r[6] || (r[7] & ~1) || (r[8] & ~1) || r[9] < 0 || r[9] > 15 || r[11] || r[13]) return false;
    if (r[14] < 0 || r[14] > 12 || r[23] || r[24] || r[25] < 1 || r[25] > 4) return false;
    float dmg, blk;
    memcpy(&dmg, r + 15, 4); memcpy(&blk, r + 16, 4);
    if (!(dmg >= 0 && dmg < 2.f) || !(blk >= 0 && blk < 2.f)) return false;
    for (int i = 17; i <= 22; ++i) if (r[i] < -1000 || r[i] > 1000) return false;
    e.type = r[14]; e.damage = dmg; e.blockDamage = blk;
    e.startup = r[17]; e.active = r[18]; e.recovery = r[19]; e.blockAdv = r[20]; e.hitAdv = r[21]; e.cancel = r[22];
    e.category = r[25];
    e.flags = (r[7] << 2) | (r[8] << 1) | (r[9] ? 1 : 0);
    // -1 = the game shows none; a recovery below 0 or an endless active count are placeholders
    e.numbers = r[17] >= 1 && r[17] <= 200 && r[18] >= 0 && r[18] <= 200 && r[19] >= 0 && r[19] <= 300 && r[20] >= -200 && r[21] >= -200 && r[22] >= 0 && r[22] <= 200;
    return true;
}
void Merge(std::map<std::string, Entry>& t, const Entry& e) {
    auto it = t.find(e.name);
    if (it == t.end()) { t[e.name] = e; return; }
    Entry& o = it->second;
    if (o.type != e.type || o.startup != e.startup || o.active != e.active || o.recovery != e.recovery || o.blockAdv != e.blockAdv || o.hitAdv != e.hitAdv || o.cancel != e.cancel)
        o.numbers = false;   // the same name with other numbers (another loadout's version): nothing says which one is meant
}

static const char* DirLetter(const std::string& w) {
    if (w == "AWAY") return "B";
    if (w == "TOWARDS") return "F";
    if (w == "DOWN") return "D";
    if (w == "UP") return "U";
    if (w == "DOWNTOWARDS" || w == "TOWARDSDOWN") return "DF";
    if (w == "DOWNAWAY" || w == "AWAYDOWN") return "DB";
    if (w == "UPTOWARDS" || w == "TOWARDSUP") return "UF";
    if (w == "UPAWAY" || w == "AWAYUP") return "UB";
    return nullptr;
}
// ForceOfMindMB -> Force Of Mind MB
static std::string Words(const std::string& t) {
    if (t == "SUPERMOVE") return "Super Move";
    bool lower = false;
    for (char c : t) if (c >= 'a' && c <= 'z') lower = true;
    if (!lower) {   // ALLCAPS word: title case, short ones (MB) as they are
        if (t.size() <= 3) return t;
        std::string w = t;
        for (size_t i = 1; i < w.size(); ++i) w[i] = (char)tolower((unsigned char)w[i]);
        return w;
    }
    std::string w;
    for (size_t i = 0; i < t.size(); ++i) {
        char c = t[i];
        bool up = c >= 'A' && c <= 'Z', dig = c >= '0' && c <= '9';
        if (i && (up || dig)) {
            char p = t[i - 1];
            bool pUp = p >= 'A' && p <= 'Z', pDig = p >= '0' && p <= '9';
            bool nLow = i + 1 < t.size() && t[i + 1] >= 'a' && t[i + 1] <= 'z';
            if ((up && (!pUp || nLow)) || (dig && !pDig)) w += ' ';
        }
        w += c;
    }
    return w;
}
std::string Notation(const std::string& name) {
    std::vector<std::string> tok;
    size_t a = 0;
    for (size_t i = 0; i <= name.size(); ++i)
        if (i == name.size() || name[i] == '_') { if (i > a) tok.push_back(name.substr(a, i - a)); a = i + 1; }
    // drop a character prefix (WW_, MN_ ...) if one is still attached
    if (tok.size() > 1 && tok[0].size() <= 4 && tok[0] != "AIR" && !DirLetter(tok[0]) && tok[0].find("ATTACK") != 0 &&
        tok[0].find("THROW") != 0 && !(tok[0][0] >= '1' && tok[0][0] <= '4'))
        tok.erase(tok.begin());
    std::string out;
    bool lastHit = false, air = false;
    auto add = [&](const std::string& piece, bool hit) {
        if (!out.empty()) out += (hit && lastHit) ? "," : " ";
        out += piece; lastHit = hit;
    };
    for (const std::string& t : tok) {
        std::string body = t;
        if (body.compare(0, 6, "ATTACK") == 0) body = body.substr(6);
        if (!body.empty() && body[0] >= '1' && body[0] <= '4') {           // a button press, maybe with a direction
            std::string rest = body.substr(1), btn(1, body[0]);
            while (rest.size() >= 2 && rest[0] == 'N' && rest[1] >= '1' && rest[1] <= '4') { btn += '+'; btn += rest[1]; rest = rest.substr(2); }   // 1N3 = 1+3
            size_t w = 0;                                                      // the direction, then what else is said (MB, DELAY ...)
            for (size_t k = rest.size(); k > 0 && !w; --k) if (DirLetter(rest.substr(0, k))) w = k;
            add(std::string(air ? "J" : "") + (w ? DirLetter(rest.substr(0, w)) : "") + btn, true);
            if (w < rest.size()) { out += " " + Words(rest.substr(w)); lastHit = false; }
            air = false;
            continue;
        }
        if (t.compare(0, 5, "THROW") == 0) {
            const char* d = DirLetter(t.substr(5));
            add(std::string(d ? d : "") + (d ? " Throw" : "Throw"), false);
            continue;
        }
        if (t == "AIR") { air = true; continue; }
        if (const char* d = DirLetter(t)) { add(d, false); continue; }
        add(Words(t), false);
    }
    return out.empty() ? name : out;
}
}   // namespace movelist
