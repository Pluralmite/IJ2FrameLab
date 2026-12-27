// IJ2FrameLab - picking characters and a stage for the next load (host-tested, tests/pickmodel_test.cpp).
#pragma once
#include <cstdint>
#include <string>

namespace pick {

struct Entry { const char* id; const char* name; };   // "CHAR_BlackCanary_MSTR", "BLACK CANARY"
constexpr int kCharCount = 41, kStageCount = 12;
extern const Entry kChars[kCharCount];                // by name
extern const Entry kStages[kStageCount];              // by name
constexpr int kCols = 4;                              // of the character grid

int CharIndex(const std::string& id);                 // any spelling the game uses ("char_blackcanary_mstr", "CHAR_Superman_B"), -1 = none of ours
// The four turtles are one character to the game (CHAR_TMNT_MSTR); the weapon in the loadout makes him one of them.
int TurtleOf(const std::string& id);                  // 1 Leonardo, 2 Michelangelo, 3 Donatello, 4 Raphael, 0 = no turtle
std::string GameChar(const std::string& id);          // the character to load
int LoadoutOf(int turtle, int worn, const int* turtles, int count);   // turtles: whose weapon is in each loadout; the one worn now if it is his, else the first, -1 = none
int StageIndex(const std::string& id);

enum class Step { P1, P2, Stage };
enum class Result { None, Moved, Load, Close };

struct Picker {
    // what the fight has now; -1 = unknown
    void OpenChars(int p1, int p2, int stage);
    void OpenStages(int p1, int p2, int stage);

    int Count() const;                                // cells on the page: characters, or stages + RANDOM
    int Cols() const { return step == Step::Stage ? 1 : kCols; }
    bool Locked(int cell) const;
    bool Move(int dx, int dy);                        // one cell; goes on at the other end
    void Set(int cell);                               // the mouse
    Result Accept(bool stageToo, uint32_t random);    // A, or X on the P2 pick: the stage list first
    Result Back();

    Step step = Step::P1;
    bool stagesOnly = false;
    int cur = 0;
    int now[3] = {-1, -1, -1};                        // P1, P2, stage of the fight that runs
    int chosen[3] = {-1, -1, -1};                     // to load; -1 = stays
    bool lockedChar[kCharCount] = {}, hiddenChar[kCharCount] = {}, lockedStage[kStageCount] = {};
};

}
