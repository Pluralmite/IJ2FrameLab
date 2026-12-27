// IJ2FrameLab - which line the fighters say next (before a match, in a clash). A clash goes on when a line has been said, and lines are not equally
// long: gone back to before a clash, the game would say the next ones, and all after it came at another time. The game's own saves leave this out.
#pragma once
#include <cstdint>
#include <memory>
#include <vector>

namespace spoken {

#pragma pack(push, 4)
struct List { uint16_t (*order)[3]; int count, room; };     // the lines of a pair, shuffled: {talk, who begins, who answers}
struct Pair { uint16_t next[2]; uint32_t pad; List list[2]; const char* name; uint8_t more[8]; };    // [0] before the match, [1] in a clash
struct Table { Pair* pairs; int count, room; };
#pragma pack(pop)
static_assert(sizeof(Pair) == 0x38, "as in the game");

struct Game {                                               // where the game keeps it
    Table* table = nullptr;
    uint8_t* picked = nullptr;                              // kPicked bytes: the lines said now
    uint8_t* until = nullptr;                               // kUntil bytes: how long
    uint8_t* who = nullptr;                                 // kWho bytes: whose list they are from
    void (*copy)(void* to, const void* from) = nullptr;     // the game's own copy of a talk
};
constexpr int kPicked = 16, kUntil = 16, kWho = 8, kTalk = 0x40;

struct Kept {
    std::shared_ptr<const std::vector<uint8_t>> lines;      // shared by all points between which nothing was said
    uint8_t now[kPicked + kUntil + kWho] = {};
    size_t swaps = 0;
};

class Talk {
public:
    void Set(const Game& g) { g_ = g; }
    bool Ready() const { return g_.table && g_.picked && g_.until && g_.who; }
    Kept Keep(const Kept* before) const;                    // before: the point kept last, may be null
    bool Put(const Kept& k);                                // false: the table is another one now
    void Swapped(void* talk);                               // the game is about to write another talk over this one
    void Forget() { swaps_.clear(); }
private:
    struct Swap { void* talk; uint8_t was[kTalk]; };
    std::vector<uint8_t> Read() const;
    Game g_;
    std::vector<Swap> swaps_;
};

}
