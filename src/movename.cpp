#include "movename.h"
#include <cctype>
#include <cstring>
#include <vector>

namespace mvn {

uint32_t Hash(const std::string& s) {
    uint32_t h = 0x811c9dc5u;
    for (unsigned char c : s) h = (h * 0x1000193u) ^ c;
    return h;
}

// ---- the fighters: the prefix of their names in the move list (from the character scripts; the same in every one of their entries)
Fighter FighterOf(const std::string& charName) {
    static const char* const k[][2] = {
        {"aquaman", "AQ"}, {"atom", "AM"}, {"atrocitus", "AT"}, {"bane", "BN"}, {"batman", "BM"}, {"blackadam", "BA"}, {"blackcanary", "BC"},
        {"blackmanta", "MN"}, {"bluebeetle", "BB"}, {"brainiac", "BR"}, {"captaincold", "CC"}, {"catwoman", "CW"}, {"cheetah", "CH"}, {"cyborg", "CY"},
        {"damianwayne", "DW"}, {"darkseid", "DS"}, {"deadshot", "DE"}, {"drfate", "DF"}, {"enchantress", "EC"}, {"firestorm", "FS"}, {"flash", "FL"},
        {"gorillagrodd", "GG"}, {"greenarrow", "GA"}, {"greenlantern", "GL"}, {"harleyquinn", "HQ"}, {"hellboy", "HB"}, {"joker", "JK"}, {"poisonivy", "PI"},
        {"raiden", "RA"}, {"redhood", "RH"}, {"scarecrow", "SC"}, {"starfire", "SF"}, {"subzero", "SZ"}, {"supergirl", "SG"}, {"superman", "SU"},
        {"swampthing", "ST"}, {"wonderwoman", "WW"},
        {"leonardo", "NT"}, {"michelangelo", "NT"}, {"donatello", "NT"}, {"raphael", "NT"}, {"tmnt", "NT"}};
    std::string n;
    for (char c : charName) n += (char)tolower((unsigned char)c);
    if (n.compare(0, 5, "char_") == 0) n = n.substr(5);
    n = n.substr(0, n.find_first_of("_."));
    Fighter f;
    for (auto& e : k) if (n == e[0]) f.prefix = e[1];
    if (f.prefix == "NT") f.alt = "TMNT";
    f.turtle = n == "leonardo" ? 1 : n == "michelangelo" ? 2 : n == "donatello" ? 3 : n == "raphael" ? 4 : 0;
    return f;
}

static std::string Lower(std::string s) { for (char& c : s) c = (char)tolower((unsigned char)c); return s; }
static std::string Upper(std::string s) { for (char& c : s) c = (char)toupper((unsigned char)c); return s; }
static bool Ends(const std::string& s, const char* e) { const size_t n = strlen(e); return s.size() >= n && s.compare(s.size() - n, n, e) == 0; }
static bool Starts(const std::string& s, const char* e) { return s.compare(0, strlen(e), e) == 0; }

// ---- the turtles: "NT_ATTACK1AWAYLEO". Whose entry it is (0 = everybody's); the tag is taken out of the name
static int TakeTurtle(std::string& n) {
    static const struct { const char* tag; int who; } k[] = {{"RALPH", 4}, {"RAPH", 4}, {"MIKE", 2}, {"LEO", 1}, {"DON", 3}};
    const std::string mb = Ends(n, "MB") ? "MB" : "";
    const std::string b = n.substr(0, n.size() - mb.size());
    for (auto& t : k) {
        if (!Ends(b, t.tag)) continue;
        n = b.substr(0, b.size() - strlen(t.tag));
        if (Ends(n, "TOWARD")) n += "S";   // (the game's NT_ATTACK3TOWARDDON)
        n += mb;
        return t.who;
    }
    return 0;
}

// ---- normals and string hits: the function's name is the entry's name in small letters
void Names::AddFunction(const std::string& fn, const Move& m) { normals_.emplace(Hash(fn), m); }   // (the first one stays)

static const char* const kJump[] = {"jumpforward", "jumpbackward", "jumpup"};
static const char* const kTurtle[] = {"", "Leonardo", "Michelangelo", "Donatello", "Raphael"};

static std::string Camel(const std::string& low) {   // attack2towards_1n3 -> Attack2Towards_1n3
    std::string o;
    for (size_t i = 0; i < low.size(); ++i) o += i == 0 || (low[i - 1] >= '0' && low[i - 1] <= '9' && low[i] != 'n') ? (char)toupper((unsigned char)low[i]) : low[i];
    return o;
}
void Names::AddNormals(const std::string& prefix) {
    std::vector<std::pair<std::string, Move>> ground;
    for (int pass = 0; pass < 2; ++pass) {   // his own version first, then what all share
        for (auto& kv : own_) {
            if (!Starts(kv.first, (prefix + "_").c_str())) continue;
            std::string n = kv.first.substr(prefix.size() + 1);
            const bool air = Starts(n, "AIR_");
            if (air) n = n.substr(4);
            if (!Starts(n, "ATTACK") || n.size() < 7 || n[6] < '1' || n[6] > '4') continue;
            const int who = f_.turtle ? TakeTurtle(n) : 0;
            if (who && who != f_.turtle) continue;
            if ((who != 0) != (pass == 0)) continue;
            Move m;
            m.known = true;
            m.entry = kv.first;
            m.name = movelist::Notation((air ? "AIR_" : "") + n);
            const std::string low = Lower(n);
            if (!air) { ground.push_back({low, m}); AddFunction(low, m); continue; }
            if (n.size() != 7) continue;   // a version of a jump attack: no function of its own name
            for (const char* j : kJump) {
                const std::string fn = low + j;
                for (const char* p : {"", "do", "continue_"}) AddFunction(p + fn, m);
                AddFunction(std::string(kTurtle[f_.turtle]) + "Attack" + n[6] + j, m);
            }
        }
    }
    // string hits the scripts have and the move list does not: known by their button presses, without list numbers
    std::vector<std::string> next, open;
    for (const char* b : {"1", "2", "3"}) for (const char* d : {"", "away", "towards", "down", "up"}) for (const char* e : {"", "n3"}) next.push_back(std::string("_") + b + e + d);
    for (auto& g : ground) open.push_back(g.first);
    for (const std::string& n : next) if (n[2] != 'n') open.push_back("attack" + n.substr(1));
    const size_t first = open.size();
    for (size_t i = 0; i < first; ++i) for (const std::string& n : next) open.push_back(open[i] + n);
    const size_t second = open.size();
    for (size_t i = first; i < second; ++i) if (normals_.count(Hash(open[i])) == 0) for (const char* n : {"_1", "_2", "_3", "_1n3"}) open.push_back(open[i] + n);
    open.push_back("attack2_1_2_2_1_2");   // (Supergirl)
    for (size_t i = 0; i < open.size(); ++i) {
        if (normals_.count(Hash(open[i]))) continue;
        Move m;
        m.known = true;
        m.name = movelist::Notation(Upper(open[i]));
        AddFunction(open[i], m);
        if (i < first) ground.push_back({open[i], m});
        else if (i < second) for (const char* p : {"Hit", "Hit_"}) AddFunction(p + open[i], m);
    }
    // the other functions of the same attack
    for (auto& g : ground) {
        for (const char* p : {"do", "overhead"}) AddFunction(p + g.first, g.second);   // the swing after the charge
        for (const std::string& n : {g.first, "A" + g.first.substr(1), Camel(g.first)}) for (const char* p : {"Hit", "Hit_"}) AddFunction(p + n, g.second);   // its second part, once it has hit
        AddFunction(g.first + "_throw", g.second);                                                   // the grab it turns into
        for (int b = 1; b <= 3; ++b) for (const char* j : kJump) AddFunction("attack" + std::to_string(b) + j + "_" + g.first.substr(6), g.second);   // on landing after a jump attack
    }
}

// ---- specials
// how the jump before it went, or what it came out of: another command for the same move
static std::string NoOrigin(const std::string& n) {
    static const char* const k[] = {"FromJU", "FromJF", "FromJB", "FromFlight", "FromFStyle", "FromCancel", "FromEvade", "JU", "JF", "JB"};
    for (const char* s : k) if (Ends(n, s) && n.size() > strlen(s) + 4) return n.substr(0, n.size() - strlen(s));
    return n;
}
static std::string NoPrefix(const std::string& n) {
    size_t us = n.find('_'), i = 0;
    bool caps = us != std::string::npos && us >= 2 && us <= 4;
    for (size_t k = 0; caps && k < us; ++k) caps = n[k] >= 'A' && n[k] <= 'Z';
    if (caps) i = us + 1;
    if (n.compare(i, 4, "gCom") == 0) i += 4;
    return n.substr(i);
}
// the name without what the scripts write differently for the same move: prefix, capitals, "_", where "Air" stands
static std::string Simple(const std::string& name) {
    std::string n = NoPrefix(name);
    for (size_t at = n.find("Air", 1); at != std::string::npos; at = n.find("Air", at + 1)) {
        const char c = at + 3 < n.size() ? n[at + 3] : 0;
        if (c >= 'a' && c <= 'z') continue;
        n = "Air" + n.substr(0, at) + n.substr(at + 3);
        break;
    }
    std::string o;
    for (char c : n) if (c != '_') o += (char)tolower((unsigned char)c);
    return o;
}

void Names::Set(const Fighter& f, const std::map<std::string, movelist::Entry>& table) {
    f_ = f;
    own_.clear(); normals_.clear(); loose_.clear(); specials_.clear(); named_.clear(); last_.clear();
    if (f.prefix.empty()) return;
    for (auto& kv : table) {
        const size_t us = kv.first.find('_');
        if (us == std::string::npos) continue;
        const std::string p = kv.first.substr(0, us);
        if (p != f.prefix && (f.alt.empty() || p != f.alt)) continue;
        own_[kv.first] = kv.second;
        if (kv.second.category != 1) named_.emplace(Hash("pFunc" + kv.first.substr(us + 1)), kv.first);
        auto r = loose_.emplace(Simple(kv.first), kv.first);
        if (!r.second) r.first->second.clear();
    }
    AddNormals(f.prefix);
}

// "NT_ATTACK3TOWARDSLEOMB" for Leonardo, "WW_ATTACK3TOWARDSMB" for Wonder Woman
std::string Names::Own(const std::string& want) const {
    std::string shared;
    for (auto& kv : own_) {
        std::string n = NoPrefix(kv.first);
        const int who = f_.turtle ? TakeTurtle(n) : 0;
        if (n != want || (who && who != f_.turtle)) continue;
        if (who) return kv.first;
        shared = kv.first;
    }
    return shared;
}
std::string Names::Link(const std::string& command) const {
    if (Starts(command, "gComSupermove")) return Own("SUPERMOVE");
    if (Starts(command, "gComFStyleEXAttack3"))   // F3 / B3 out of a string, for meter
        return Own(command.find("Towards") != std::string::npos ? "TOWARDS_BOUNCE_CANCEL" : "AWAY_BOUNCE_CANCEL");
    static const struct { const char* command; const char* entry; } same[] = {   // written differently, the same move
        {"BM_AirStraightBatarang", "BM_AirStraightBat"}, {"BM_AirDownwardBatarang", "BM_AirDownwardBat"},
        {"CC_IceBlastUpwards", "CC_UpwardIceBlast"}, {"CC_IceBlastUpwardsMB", "CC_UpwardIceBlastMB"}};
    const std::string plain = NoOrigin(command);
    for (const std::string& n : {command, plain}) {
        if (own_.count(n)) return n;
        for (auto& s : same) if (n == s.command && own_.count(s.entry)) return s.entry;
        auto it = loose_.find(Simple(n));
        if (it != loose_.end()) return it->second;   // ("" = more than one: none)
    }
    return "";
}

std::string Names::TextFor(const std::string& command, const std::string& entry, const Text& text) const {
    if (Starts(command, "gComThrow") || command == "MoveListThrow") return "Throw";
    std::string t;
    const std::string plain = NoOrigin(command);
    const std::string n = !entry.empty() ? entry : plain;
    if (Ends(n, "MB")) {   // the move and that it is burned: the list's own line may say no more than "Meter Burn"
        std::string base = n.substr(0, n.size() - 2);
        if (Ends(base, "_")) base.pop_back();
        if (text(base, t) && !t.empty()) return t + " MB";
    }
    for (const std::string& k : {entry, command, plain}) if (!k.empty() && text(k, t) && !t.empty()) return t;
    if (Starts(command, "gComSupermove")) return "Super Move";
    if (Starts(command, "gComFStyleEXAttack3")) return command.find("Towards") != std::string::npos ? "F3 Bounce Cancel" : "B3 Bounce Cancel";
    // nothing in the game's texts: the internal name in words
    std::string w = NoPrefix(plain);
    if (Starts(w, "Attack") && w.size() > 6 && w[6] >= '1' && w[6] <= '4') {   // Attack2_1_1n3HitMB -> 2,1,1+3 MB
        const size_t hit = w.rfind("Hit");
        if (hit != std::string::npos) w = w.substr(0, hit) + w.substr(hit + 3);
        return movelist::Notation(Upper(w));
    }
    if (w == "Gimmick") return "Character Power";
    if (Starts(w, "Gimmick") && w.size() > 9) w = w.substr(w[7] == '_' ? 8 : 7);
    return movelist::Notation(w);
}

const Move& Names::Special(const std::string& command, const Text& text) {
    last_ = NoOrigin(command);
    auto it = specials_.find(command);
    if (it != specials_.end()) return it->second;
    Move m;
    m.known = m.special = true;
    m.entry = f_.prefix.empty() ? "" : Link(command);
    m.name = TextFor(command, m.entry, text);
    return specials_[command] = m;
}

// Which of the fighter's commands that start this function? Mostly it is one, or one for each way the jump before it went.
std::string Names::Pick(uint32_t function, const std::vector<std::string>& registered, const Text& text) {
    if (registered.empty()) return "";
    const std::string before = last_;
    bool same = true;
    const Move first = Special(registered[0], text);
    for (const std::string& r : registered) { const Move& m = Special(r, text); same = same && m.entry == first.entry && m.name == first.name; }
    last_ = before;
    if (same) return registered[0];
    for (const std::string& r : registered) if (!before.empty() && (NoOrigin(r) == before || NoOrigin(r) == before + "MB")) return r;   // Red Hood burns both parries with one function
    for (const std::string& r : registered) if (Hash("pFunc" + NoPrefix(NoOrigin(r))) == function) return r;
    return "";
}

const Move& Names::Get(uint32_t function, bool byCommand, const std::string& command, const std::vector<std::string>& registered, const Text& text) {
    static const Move none;
    static const Move several = [] { Move m; m.known = m.special = true; return m; }();   // a special, but which one cannot be told: no name
    if (!command.empty() && byCommand) return Special(command, text);
    auto it = normals_.find(function);
    if (it != normals_.end()) return it->second;
    const std::string picked = Pick(function, registered, text);
    if (!picked.empty()) return Special(picked, text);
    if (!registered.empty()) return several;
    auto n = named_.find(function);
    if (n != named_.end()) return Special(n->second, text);
    return command.empty() ? none : Special(command, text);   // a later part of the special that is running
}

}   // namespace mvn
