// IJ2FrameLab - see pickmodel.h
#include "pickmodel.h"
#include <cctype>

namespace pick {

// the game's own table (PlayerSelect.mko), sorted by the names it shows; its TMNT are four here
const Entry kChars[kCharCount] = {
    {"CHAR_Aquaman_MSTR", "AQUAMAN"}, {"CHAR_Atom_MSTR", "ATOM"}, {"CHAR_Atrocitus_MSTR", "ATROCITUS"}, {"CHAR_Bane_MSTR", "BANE"}, {"CHAR_Batman_MSTR", "BATMAN"},
    {"CHAR_BlackAdam_MSTR", "BLACK ADAM"}, {"CHAR_BlackCanary_MSTR", "BLACK CANARY"}, {"CHAR_BlackManta_MSTR", "BLACK MANTA"}, {"CHAR_BlueBeetle_MSTR", "BLUE BEETLE"},
    {"CHAR_Brainiac_MSTR", "BRAINIAC"}, {"CHAR_CaptainCold_MSTR", "CAPTAIN COLD"}, {"CHAR_Catwoman_MSTR", "CATWOMAN"}, {"CHAR_Cheetah_MSTR", "CHEETAH"}, {"CHAR_Cyborg_MSTR", "CYBORG"},
    {"CHAR_Darkseid_MSTR", "DARKSEID"}, {"CHAR_Deadshot_MSTR", "DEADSHOT"}, {"CHAR_Donatello_MSTR", "DONATELLO"}, {"CHAR_DrFate_MSTR", "DR. FATE"}, {"CHAR_Enchantress_MSTR", "ENCHANTRESS"}, {"CHAR_Firestorm_MSTR", "FIRESTORM"},
    {"CHAR_Flash_MSTR", "FLASH"}, {"CHAR_GorillaGrodd_MSTR", "GORILLA GRODD"}, {"CHAR_GreenArrow_MSTR", "GREEN ARROW"}, {"CHAR_GreenLantern_MSTR", "GREEN LANTERN"},
    {"CHAR_HarleyQuinn_MSTR", "HARLEY QUINN"}, {"CHAR_Hellboy_MSTR", "HELLBOY"}, {"CHAR_Joker_MSTR", "JOKER"},
    {"CHAR_Leonardo_MSTR", "LEONARDO"}, {"CHAR_Michelangelo_MSTR", "MICHELANGELO"}, {"CHAR_PoisonIvy_MSTR", "POISON IVY"}, {"CHAR_Raiden_MSTR", "RAIDEN"}, {"CHAR_Raphael_MSTR", "RAPHAEL"},
    {"CHAR_RedHood_MSTR", "RED HOOD"}, {"CHAR_DamianWayne_MSTR", "ROBIN"}, {"CHAR_Scarecrow_MSTR", "SCARECROW"}, {"CHAR_StarFire_MSTR", "STARFIRE"}, {"CHAR_SubZero_MSTR", "SUB-ZERO"},
    {"CHAR_Supergirl_MSTR", "SUPERGIRL"}, {"CHAR_Superman_MSTR", "SUPERMAN"}, {"CHAR_SwampThing_MSTR", "SWAMP THING"}, {"CHAR_WonderWoman_MSTR", "WONDER WOMAN"},
};
const Entry kStages[kStageCount] = {
    {"BGND_ArkhamAsylum", "ARKHAM ASYLUM"}, {"BGND_Atlantis", "ATLANTIS"}, {"BGND_BatCave", "BATCAVE"}, {"BGND_BrainiacShip", "BRAINIAC'S SKULL SHIP"},
    {"BGND_FortressOfSolitude", "FORTRESS OF SOLITUDE"}, {"BGND_GorillaCity", "GORILLA CITY"}, {"BGND_GothamCity", "GOTHAM CITY"}, {"BGND_JokerPlayground", "JOKER'S PLAYGROUND"},
    {"BGND_Kahndaq", "KAHNDAQ"}, {"BGND_Metropolis", "METROPOLIS"}, {"BGND_RedSunPrison", "RED SUN PRISON"}, {"BGND_SlaughterSwamp", "SLAUGHTER SWAMP"},
};

static std::string Middle(const std::string& id) {   // "CHAR_BlackCanary_MSTR" -> "blackcanary"
    const size_t a = id.find('_');
    if (a == std::string::npos) return "";
    const size_t b = id.find('_', a + 1);
    std::string m = id.substr(a + 1, b == std::string::npos ? b : b - a - 1);
    for (char& c : m) c = (char)tolower((unsigned char)c);
    return m;
}
static int Find(const Entry* e, int n, const std::string& m) {
    if (!m.empty()) for (int i = 0; i < n; ++i) if (Middle(e[i].id) == m) return i;
    return -1;
}
int CharIndex(const std::string& id) {
    const std::string m = Middle(id);
    return Find(kChars, kCharCount, m == "tmnt" ? "leonardo" : m);   // without a weapon the game shows Leonardo
}
int TurtleOf(const std::string& id) {
    static const char* const who[] = {"leonardo", "michelangelo", "donatello", "raphael"};
    const std::string m = Middle(id);
    for (int i = 0; i < 4; ++i) if (m == who[i]) return i + 1;
    return 0;
}
std::string GameChar(const std::string& id) { return TurtleOf(id) ? "CHAR_TMNT_MSTR" : id; }
int LoadoutOf(int turtle, int worn, const int* turtles, int count) {
    if (worn >= 0 && worn < count && turtles[worn] == turtle) return worn;
    for (int i = 0; i < count; ++i) if (turtles[i] == turtle) return i;
    return -1;
}
int StageIndex(const std::string& id) { return Find(kStages, kStageCount, Middle(id)); }

static int Start(int now) { return now < 0 ? 0 : now; }
void Picker::OpenChars(int p1, int p2, int stage) {
    now[0] = p1; now[1] = p2; now[2] = stage;
    chosen[0] = chosen[1] = chosen[2] = -1;
    stagesOnly = false; step = Step::P1; cur = Start(p1);
}
void Picker::OpenStages(int p1, int p2, int stage) {
    OpenChars(p1, p2, stage);
    stagesOnly = true; step = Step::Stage; cur = Start(stage);
}
int Picker::Count() const { return step == Step::Stage ? kStageCount + 1 : kCharCount; }
bool Picker::Locked(int c) const {
    if (step == Step::Stage) return c < kStageCount && c != now[2] && lockedStage[c];
    return c != now[(int)step] && (lockedChar[c] || hiddenChar[c]);
}
void Picker::Set(int c) { if (c >= 0 && c < Count()) cur = c; }
bool Picker::Move(int dx, int dy) {
    const int n = Count(), cols = Cols(), was = cur;
    if (dx && cols > 1) cur = (cur + dx + n) % n;
    if (dy) {
        const int c = cur % cols, rows = (n - c + cols - 1) / cols;   // cells of this column
        cur = c + cols * ((cur / cols + dy + rows) % rows);
    }
    return cur != was;
}
Result Picker::Accept(bool stageToo, uint32_t random) {
    if (Locked(cur)) return Result::None;
    if (step == Step::Stage) {
        int s = cur;
        if (s == kStageCount) {
            int free[kStageCount], n = 0;
            for (int i = 0; i < kStageCount; ++i) if (!lockedStage[i] && i != now[2]) free[n++] = i;
            if (!n) return Result::None;
            s = free[random % (uint32_t)n];
        }
        chosen[2] = s;
        return Result::Load;
    }
    const int p = (int)step;
    chosen[p] = cur == now[p] ? -1 : cur;
    if (step == Step::P1) { step = Step::P2; cur = Start(chosen[1] >= 0 ? chosen[1] : now[1]); return Result::Moved; }
    if (!stageToo) return Result::Load;
    step = Step::Stage; cur = Start(now[2]);
    return Result::Moved;
}
Result Picker::Back() {
    if (stagesOnly || step == Step::P1) return Result::Close;
    step = step == Step::Stage ? Step::P2 : Step::P1;
    const int p = (int)step;
    cur = Start(chosen[p] >= 0 ? chosen[p] : now[p]);
    return Result::Moved;
}

}
