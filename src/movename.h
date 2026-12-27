// IJ2FrameLab - which move a fighter is doing, from the game's own ids. Nothing is worked out from frame counts: a move is
// either known by its id or has no name. No Windows in here (host tests: tests/movename_test.cpp).
#pragma once
#include "movelist.h"
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace mvn {

uint32_t Hash(const std::string& function);          // the game's id of a script function: FNV-1 of its name

struct Fighter {
    std::string prefix;    // of his entries in the move list ("WW"), "" = not a character we know
    std::string alt;       // the turtles' specials have another one
    int turtle = 0;        // 1 Leonardo, 2 Michelangelo, 3 Donatello, 4 Raphael
};
Fighter FighterOf(const std::string& charName);      // "char_wonderwoman_mstr"

struct Move {
    bool known = false;
    bool special = false;  // has a command of its own (specials, supers, throws, bounce cancels); else a normal / string hit
    std::string entry;     // its entry in the game's move list, "" = there is none
    std::string name;      // for the screen: "1,1,3", or the game's text for the special
};

class Names {
public:
    typedef std::function<bool(const std::string& key, std::string& text)> Text;   // the game's text for a move-list name
    void Set(const Fighter& f, const std::map<std::string, movelist::Entry>& table);   // a new fighter or a new move list
    // function: the attack function that was started last
    // command: the special the fighter is in ("" = none), byCommand: it is what was started last. Out of a string a special starts
    //   without it: then `registered`, the commands of the fighter that start this very function, says which one it is
    const Move& Get(uint32_t function, bool byCommand, const std::string& command, const std::vector<std::string>& registered, const Text& text);

private:
    void AddNormals(const std::string& prefix);
    void AddFunction(const std::string& function, const Move& m);
    const Move& Special(const std::string& command, const Text& text);
    std::string Pick(uint32_t function, const std::vector<std::string>& registered, const Text& text);
    std::string Own(const std::string& name) const;
    std::string Link(const std::string& command) const;
    std::string TextFor(const std::string& command, const std::string& entry, const Text& text) const;
    Fighter f_;
    std::map<std::string, movelist::Entry> own_;     // his part of the table
    std::unordered_map<uint32_t, Move> normals_;     // function -> move
    std::map<std::string, std::string> loose_;       // simplified name -> entry, "" = more than one
    std::map<std::string, Move> specials_;           // command -> move (asked before)
    std::unordered_map<uint32_t, std::string> named_;   // "pFunc" + the name of an entry -> the entry
    std::string last_;                               // the special before this one, or this one
};

// Whose name a stretch of the frame bar gets: the move that is running until its first hitbox comes out. What starts after that
// (a cancel, the meter burn) belongs to the next stretch.
struct Stretch {
    Move move;
    void Begin() { move = before_ = Move(); }      // out of neutral
    void Next() { before_ = move; move = Move(); }   // a cancel, the next hit
    void Frame(bool seenActive, const Move& running) {
        if (seenActive) return;
        if (running.known) move = running;
        else if (!move.known) move = before_;      // every move has a name: a function without one is a later part of the move before it
    }
private:
    Move before_;
};

}   // namespace mvn
