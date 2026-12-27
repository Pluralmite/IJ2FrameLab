// host tests: which move is running, from the game's own ids (movename), and the move list's records (movelist_names)
#include "movename.h"
#include "movelist.h"
#include <cstdio>
#include <cstring>

static int bad = 0, n = 0;
#define CHECK(name, cond) do { ++n; if (cond) printf("ok   %s\n", name); else { ++bad; printf("FAIL %s (line %d)\n", name, __LINE__); } } while (0)

typedef std::map<std::string, movelist::Entry> Tab;
static void Add(Tab& t, const char* name, int st, int ac, int re, int cat) {
    movelist::Entry e;
    e.name = name; e.startup = st; e.active = ac; e.recovery = re; e.category = cat; e.numbers = true;
    movelist::Merge(t, e);
}
static Tab Ww() {
    Tab t;
    Add(t, "WW_ATTACK1", 9, 2, 14, 1); Add(t, "WW_ATTACK1_1", 11, 2, 20, 1); Add(t, "WW_ATTACK1_1_3", 13, 3, 22, 1);
    Add(t, "WW_ATTACK2AWAY", 12, 3, 20, 1); Add(t, "WW_ATTACK3TOWARDS", 28, 2, 24, 1); Add(t, "WW_ATTACK3TOWARDSMB", 28, 2, 24, 1);
    Add(t, "WW_AIR_ATTACK2", 7, 8, 24, 1); Add(t, "WW_TOWARDS_BOUNCE_CANCEL", 29, 3, 28, 1);
    Add(t, "WW_ShoulderCharge", 8, 16, 12, 2); Add(t, "WW_ShoulderChargeMB", 12, 4, 32, 2);
    Add(t, "WW_AirShieldToss", 12, 8, 45, 2); Add(t, "WW_AirShieldTossDownward", 7, 9, 45, 2); Add(t, "WW_SUPERMOVE", 21, 5, 46, 2);
    Add(t, "SG_AirGrab", 5, 5, 5, 2);   // the other fighter's
    return t;
}
static bool NoText(const std::string&, std::string&) { return false; }
static bool GameText(const std::string& k, std::string& o) {
    if (k == "WW_ShoulderCharge") { o = "Amalthean Charge"; return true; }
    if (k == "WW_ShoulderChargeMB") { o = "Meter Burn"; return true; }
    if (k == "WW_OnlyMB") { o = "Only Burn"; return true; }
    return false;
}
static uint32_t F(const char* s) { return mvn::Hash(s); }
static const std::vector<std::string> kNone;

int main() {
    // ---- the game's ids: function names from its scripts with the ids stored next to them
    CHECK("id of attack1", mvn::Hash("attack1") != mvn::Hash("attack1_1"));
    CHECK("FNV-1, not 1a", mvn::Hash("a") == ((0x811c9dc5u * 0x1000193u) ^ 'a'));

    // ---- who is who
    CHECK("Wonder Woman", mvn::FighterOf("char_wonderwoman_mstr").prefix == "WW");
    CHECK("Black Manta is not BM", mvn::FighterOf("char_blackmanta_mstr").prefix == "MN");
    CHECK("The Flash", mvn::FighterOf("char_flash_mstr").prefix == "FL");
    CHECK("Raphael", mvn::FighterOf("char_raphael_mstr").prefix == "NT" && mvn::FighterOf("char_raphael_mstr").alt == "TMNT");
    CHECK("nobody we know", mvn::FighterOf("char_somebody_mstr").prefix.empty());

    mvn::Names w;
    w.Set(mvn::FighterOf("char_wonderwoman_mstr"), Ww());
    // ---- the report: a special is itself, whatever its start-up looks like
    {
        const mvn::Move& m = w.Get(F("pFuncShoulderCharge"), true, "WW_ShoulderCharge", kNone, NoText);
        CHECK("shield bash is not an air shield toss", m.known && m.special && m.entry == "WW_ShoulderCharge" && m.name == "Shoulder Charge");
        const mvn::Move& t = w.Get(F("pFuncX"), true, "WW_ShoulderCharge", kNone, GameText);
        CHECK("the game's text", t.name == "Shoulder Charge" || t.name == "Amalthean Charge");   // (cached name of the first call)
    }
    mvn::Names g;
    g.Set(mvn::FighterOf("char_wonderwoman_mstr"), Ww());
    CHECK("the game's own text", g.Get(1, true, "WW_ShoulderCharge", kNone, GameText).name == "Amalthean Charge");
    CHECK("meter burn: the move and MB", g.Get(1, true, "WW_ShoulderChargeMB", kNone, GameText).name == "Amalthean Charge MB" && g.Get(1, true, "WW_ShoulderChargeMB", kNone, GameText).entry == "WW_ShoulderChargeMB");
    CHECK("meter burn without a base", g.Get(1, true, "WW_OnlyMB", kNone, GameText).name == "Only Burn");
    CHECK("out of a jump", g.Get(1, true, "WW_AirShieldTossDownwardFromJU", kNone, GameText).entry == "WW_AirShieldTossDownward" && g.Get(1, true, "WW_AirShieldTossDownwardFromJU", kNone, GameText).name == "Air Shield Toss Downward");
    CHECK("not in the list: name, no entry", g.Get(1, true, "WW_AirDashForwardFromJF", kNone, GameText).entry.empty() && g.Get(1, true, "WW_AirDashForwardFromJF", kNone, GameText).name == "Air Dash Forward");
    CHECK("never the other fighter's entry", g.Get(1, true, "SG_AirGrab", kNone, GameText).entry.empty() && g.Get(1, true, "SG_AirGrab", kNone, GameText).name == "Air Grab");
    CHECK("super", g.Get(1, true, "gComSupermove", kNone, GameText).entry == "WW_SUPERMOVE");
    CHECK("throw", g.Get(1, true, "gComThrowFwdOut", kNone, GameText).name == "Throw" && g.Get(1, true, "gComThrowFwdOut", kNone, GameText).entry.empty());
    CHECK("bounce cancel out of a string", g.Get(1, true, "gComFStyleEXAttack3TowardsFF", kNone, GameText).entry == "WW_TOWARDS_BOUNCE_CANCEL" && g.Get(F("fstyle2in1attack3towards"), false, "", {"gComFStyleEXAttack3TowardsFF", "gComFStyleEXAttack3TowardsDF"}, GameText).entry == "WW_TOWARDS_BOUNCE_CANCEL");
    CHECK("its name when the game has no text", w.Get(F("fstyle2in1attack3towards"), false, "", {"gComFStyleEXAttack3TowardsFF"}, NoText).name == "F3 Bounce Cancel");

    // ---- the second report: out of a string a special starts without its command; the fighter's list of commands knows its function
    {
        mvn::Names c; c.Set(mvn::FighterOf("char_wonderwoman_mstr"), Ww());
        const mvn::Move& m = c.Get(F("pFuncShoulderCharge"), false, "", {"WW_ShoulderCharge"}, GameText);
        CHECK("a special out of a string", m.known && m.special && m.entry == "WW_ShoulderCharge" && m.name == "Amalthean Charge");
        CHECK("its meter burn, raw (the command is still the first one)", c.Get(F("pFuncShoulderChargeMB"), false, "WW_ShoulderCharge", {"WW_ShoulderChargeMB"}, GameText).entry == "WW_ShoulderChargeMB");
        CHECK("its meter burn in a combo", c.Get(F("pFuncShoulderChargeMB"), false, "", {"WW_ShoulderChargeMB"}, GameText).name == "Amalthean Charge MB");
        CHECK("one function for every jump direction", c.Get(F("pFuncAirShieldToss"), false, "", {"WW_AirShieldTossFromJU", "WW_AirShieldTossFromJF", "WW_AirShieldToss"}, GameText).entry == "WW_AirShieldToss");
        CHECK("not in the fighter's list, but the function has the move's name", c.Get(F("pFuncAirShieldTossDownward"), false, "", kNone, GameText).entry == "WW_AirShieldTossDownward");
        CHECK("a normal stays a normal", c.Get(F("attack1_1_3"), false, "", kNone, GameText).entry == "WW_ATTACK1_1_3");
    }
    {   // Red Hood: one function burns both parries
        Tab t;
        Add(t, "RH_HighParry", 1, 1, 1, 2); Add(t, "RH_HighParryMB", 1, 1, 1, 2); Add(t, "RH_LowParry", 2, 2, 2, 2); Add(t, "RH_LowParryMB", 2, 2, 2, 2);
        mvn::Names r; r.Set(mvn::FighterOf("char_redhood_mstr"), t);
        const std::vector<std::string> both = {"RH_HighParryMB", "RH_LowParryMB"};
        CHECK("two moves, one function: neither without a hint but its name", r.Get(F("pFuncHighParryMB"), false, "", both, NoText).entry == "RH_HighParryMB");
        r.Get(F("pFuncLowParry"), false, "", {"RH_LowParry"}, NoText);
        CHECK("... the one of the move before it", r.Get(F("pFuncHighParryMB"), false, "", both, NoText).entry == "RH_LowParryMB");
        CHECK("... on every frame of it", r.Get(F("pFuncHighParryMB"), false, "", both, NoText).entry == "RH_LowParryMB");
        const mvn::Move open = r.Get(F("somethingElse"), false, "", {"RH_Shot", "RH_Knife"}, NoText);
        CHECK("two moves and no hint: no name", open.known && open.name.empty() && open.entry.empty());
        mvn::Stretch s; s.Begin(); s.Frame(false, g.Get(F("attack1"), false, "", kNone, GameText)); s.Next(); s.Frame(false, open);
        CHECK("... and not the one of the move before it", s.move.name.empty());
    }

    // ---- normals and string hits by function
    CHECK("1", w.Get(F("attack1"), false, "", kNone, NoText).entry == "WW_ATTACK1" && w.Get(F("attack1"), false, "", kNone, NoText).name == "1" && !w.Get(F("attack1"), false, "", kNone, NoText).special);
    CHECK("1,1,3", w.Get(F("attack1_1_3"), false, "", kNone, NoText).name == "1,1,3");
    CHECK("jump-in", w.Get(F("attack2jumpbackward"), false, "", kNone, NoText).entry == "WW_AIR_ATTACK2");
    CHECK("the normal after a jump-in", w.Get(F("attack1jumpforward_2away"), false, "", kNone, NoText).entry == "WW_ATTACK2AWAY");
    CHECK("charged F3", w.Get(F("doattack3towards"), false, "", kNone, NoText).entry == "WW_ATTACK3TOWARDS");
    CHECK("a string hit without a list entry", w.Get(F("attack1_1_2"), false, "", kNone, NoText).known && w.Get(F("attack1_1_2"), false, "", kNone, NoText).entry.empty() && w.Get(F("attack1_1_2"), false, "", kNone, NoText).name == "1,1,2");
    CHECK("a string after a special (its command is still set)", w.Get(F("attack1"), false, "WW_ShoulderCharge", kNone, NoText).entry == "WW_ATTACK1");
    CHECK("the special's own follow-up function", w.Get(F("HitShoulderCharge"), false, "WW_ShoulderCharge", kNone, NoText).entry == "WW_ShoulderCharge");
    CHECK("a special started inside the running script: an old normal's id does not count", w.Get(F("attack1"), true, "WW_ShoulderCharge", kNone, NoText).entry == "WW_ShoulderCharge");
    CHECK("something else: no name", !w.Get(F("whatever"), false, "", kNone, NoText).known && w.Get(F("whatever"), false, "", kNone, NoText).name.empty());

    // ---- names that are written another way in the list
    {
        Tab t;
        Add(t, "CH_AirGrab", 5, 5, 5, 2); Add(t, "CH_GIMMICK", 5, 5, 5, 2); Add(t, "CH_AirPounce", 5, 5, 5, 2); Add(t, "CH_TWO_A", 1, 1, 1, 2); Add(t, "CH_TWOA", 2, 2, 2, 2);
        mvn::Names c; c.Set(mvn::FighterOf("char_cheetah_mstr"), t);
        CHECK("another character's prefix on an own move", c.Get(1, true, "SG_AirGrabFromJF", kNone, NoText).entry == "CH_AirGrab");
        CHECK("capitals", c.Get(1, true, "CH_Gimmick", kNone, NoText).entry == "CH_GIMMICK");
        CHECK("Air at the end", c.Get(1, true, "CH_PounceAir", kNone, NoText).entry == "CH_AirPounce");
        CHECK("two candidates: none", c.Get(1, true, "CH_TwoA", kNone, NoText).entry.empty());
    }
    // ---- turtles: each has his own version
    {
        Tab t;
        Add(t, "NT_ATTACK1AWAYLEO", 1, 1, 1, 1); Add(t, "NT_ATTACK1AWAYRAPH", 2, 2, 2, 1); Add(t, "NT_ATTACK3TOWARDDON", 3, 3, 3, 2); Add(t, "NT_ATTACK2DOWNRALPH", 4, 4, 4, 1);
        Add(t, "TMNT_ShellDiveAir", 7, 15, 20, 2); Add(t, "NT_AIR_ATTACK2DON", 5, 5, 5, 1);
        mvn::Names r, d; r.Set(mvn::FighterOf("char_raphael_mstr"), t); d.Set(mvn::FighterOf("char_donatello_mstr"), t);
        CHECK("Raphael's B1", r.Get(F("attack1away"), false, "", kNone, NoText).entry == "NT_ATTACK1AWAYRAPH" && r.Get(F("attack1away"), false, "", kNone, NoText).name == "B1");
        CHECK("Raphael's D2 (RALPH)", r.Get(F("attack2down"), false, "", kNone, NoText).entry == "NT_ATTACK2DOWNRALPH");
        CHECK("Donatello's F3 (TOWARD)", d.Get(F("doattack3towards"), false, "", kNone, NoText).entry == "NT_ATTACK3TOWARDDON" && d.Get(F("doattack3towards"), false, "", kNone, NoText).name == "F3");
        CHECK("Donatello has no B1 entry here", d.Get(F("attack1away"), false, "", kNone, NoText).entry.empty());
        CHECK("Donatello's jump 2", d.Get(F("DonatelloAttack2jumpforward"), false, "", kNone, NoText).entry == "NT_AIR_ATTACK2DON");
        CHECK("turtle special", r.Get(1, true, "TMNT_ShellDiveAirFromJU", kNone, NoText).entry == "TMNT_ShellDiveAir");
    }

    // ---- the stretches of the frame bar
    {
        const mvn::Move charge = g.Get(1, true, "WW_ShoulderCharge", kNone, GameText), burn = g.Get(1, true, "WW_ShoulderChargeMB", kNone, GameText), one = g.Get(F("attack1"), false, "", kNone, GameText);
        mvn::Stretch s;
        s.Begin(); s.Frame(false, one); s.Frame(false, one); s.Frame(true, charge);   // 1 hits and is cancelled into the charge
        CHECK("a cancel does not rename the move before it", s.move.entry == "WW_ATTACK1");
        s.Begin(); s.Frame(false, charge); s.Frame(true, burn);
        CHECK("nor does the meter burn after the hit", s.move.entry == "WW_ShoulderCharge");
        s.Begin(); s.Frame(false, one); s.Frame(false, charge);
        CHECK("cancelled before it was out: what comes out", s.move.entry == "WW_ShoulderCharge");
        s.Begin(); s.Frame(false, charge); s.Frame(false, mvn::Move());
        CHECK("a later part of the same move", s.move.entry == "WW_ShoulderCharge");
        s.Begin(); s.Frame(false, one); s.Next(); s.Frame(false, charge); s.Next(); s.Frame(false, mvn::Move());
        CHECK("the second part of a special in a combo", s.move.entry == "WW_ShoulderCharge");
        s.Next(); s.Frame(false, one);
        CHECK("and then the next move", s.move.entry == "WW_ATTACK1");
        s.Begin(); s.Frame(false, mvn::Move());
        CHECK("nothing known: no name", !s.move.known && s.move.name.empty());
    }
    // ---- names without a text of the game
    CHECK("a string's meter burn", g.Get(1, true, "WW_Attack2_1_1n3HitMB", kNone, NoText).name == "2,1,1+3 MB");
    CHECK("the character power", g.Get(1, true, "WW_Gimmick", kNone, NoText).name == "Character Power" && g.Get(1, true, "WW_GimmickAthena", kNone, NoText).name == "Athena");
    CHECK("the second part of a hit", w.Get(F("HitAttack2Away"), false, "", kNone, NoText).entry == "WW_ATTACK2AWAY" && w.Get(F("HitAttack1_1_3"), false, "", kNone, NoText).entry == "WW_ATTACK1_1_3");

    // ---- the move list's records
    int32_t rec[26] = {0, 0, 1, 2, 0, 0, 0, 1, 0, 0, 729523655, 0, 0, 0, 2, 0, 0, 8, 16, 12, -16, 41, 29, 0, 0, 2};   // WW_ShoulderCharge
    float dmg = 0.07f, blk = 0.019f; memcpy(&rec[15], &dmg, 4); memcpy(&rec[16], &blk, 4);
    movelist::Entry e;
    CHECK("an entry with an ability id", movelist::ParseRecord(rec, e) && e.startup == 8 && e.active == 16 && e.recovery == 12 && e.blockAdv == -16 && e.hitAdv == 41 && e.cancel == 29 && e.category == 2 && e.numbers);
    { int32_t r[26]; memcpy(r, rec, sizeof(r)); r[9] = 6; CHECK("header count above 1", movelist::ParseRecord(r, e)); }
    { int32_t r[26]; memcpy(r, rec, sizeof(r)); r[17] = r[18] = r[19] = -1; CHECK("no frame data: an entry without numbers", movelist::ParseRecord(r, e) && !e.numbers); }
    { int32_t r[26]; memcpy(r, rec, sizeof(r)); r[19] = -39; CHECK("placeholder recovery: no numbers", movelist::ParseRecord(r, e) && !e.numbers); }
    { int32_t r[26]; memcpy(r, rec, sizeof(r)); r[5] = 7; CHECK("not a record", !movelist::ParseRecord(r, e)); }
    { int32_t r[26]; memcpy(r, rec, sizeof(r)); r[25] = 9; CHECK("no such category", !movelist::ParseRecord(r, e)); }
    {
        Tab t; Add(t, "GA_GimmickInto", 23, 5, 5, 2); Add(t, "GA_GimmickInto", 23, 5, 5, 2);
        CHECK("twice the same: fine", t["GA_GimmickInto"].numbers);
        Add(t, "GA_GimmickInto", 24, 5, 5, 2); Add(t, "GA_GimmickInto", 23, 5, 5, 2);
        CHECK("two versions: no numbers", !t["GA_GimmickInto"].numbers);
    }
    CHECK("notation with MB", movelist::Notation("WW_ATTACK3TOWARDSMB") == "F3 MB" && movelist::Notation("BN_ATTACK2TOWARDS_1N3MB") == "F2,1+3 MB");
    CHECK("notation as before", movelist::Notation("ATTACK1AWAY_1_3UP") == "B1,1,U3" && movelist::Notation("AIR_ATTACK2") == "J2" && movelist::Notation("WW_ShoulderCharge") == "Shoulder Charge");
    printf("%d tests, %d failed\n", n, bad);
    return bad ? 1 : 0;
}
