// IJ2FrameLab - the game's 6000 places for objects, shared out while a whole fight is kept.
// Each object has a place in a fixed table for as long as its memory is there. A save holds on to everything that was thrown away after it, so with
// a save for every moment of a fight the places are gone after a minute, and the next hit cannot be made. Here an object that was thrown away lends
// its place to the ones that are made later, and has it back when the fight goes back to where it was in use: whoever had it in between is
// gone by then. Only an object the saves know of (it goes away in a rewind) may borrow one.
// No game in here: the table, the head of the chain of free places, how many are free and the next serial number are the game's.
#pragma once
#include <cstdint>
#include <deque>
#include <unordered_map>
#include <vector>

namespace places {

constexpr uint32_t kPlaces = 6000;
constexpr uint32_t kFree = 0x80000000, kGone = 0x40000000, kEnd = 0xFFFFFFFF;   // of an entry: free (the rest is the next free one), thrown away; no next one
constexpr int kPlaceAt = 8;                                                    // in an object: its place

class Book {
public:
    void Init(uint32_t* table, uint32_t* head, uint32_t* count, uint32_t* serial) { t_ = table; head_ = head; count_ = count; serial_ = serial; owners_.assign(kPlaces, 0); at_.assign(kPlaces, -1); }
    bool Ready() const { return t_ != nullptr; }
    // each of these before the game's own function
    void Retired(uint8_t* o);                  // thrown away, but some save still knows it
    void Revived(uint8_t* o);                  // it is back
    void Final(uint8_t* o);                    // no save knows it any more
    void Making(uint8_t* o, bool known);       // a new object gets a place; known = the saves know of it
    void Saved(bool lend);                     // a save was made; lend = what was thrown away kAge saves ago lends its place
    void Forget() { waiting_.clear(); queue_.clear(); }                         // nothing new is lent; what is lent stays so
    void Close();                              // the game goes on without us: all places that are not in use are its own again
    size_t Lent() const { return lent_.size(); }
    size_t Waiting() const { return waiting_.size(); }
    size_t Spare() const { return spare_.size(); }                              // free, but only for objects the saves know of
    uint32_t Free() const { return *count_; }                                   // in the game's chain
    int Clashes() const { return clashes_; }   // the place was not free when its object came back: it got a new one
    int Stale() const { return stale_; }       // objects that went with another one, without a word: seen when their memory is used again
    static constexpr uint32_t kAge = 10;       // the game itself lets go after nine saves

private:
    struct Place { uint32_t at, serial; bool aside; };   // aside: it had to give the place up; if it is used again it is a new object to all others
    uint32_t& Of(uint8_t* o) { return *(uint32_t*)(o + kPlaceAt); }
    void Push(uint32_t i) { t_[i] = *head_ < kPlaces ? *head_ | kFree : kEnd; *head_ = i; ++*count_; }
    uint32_t Pop() { const uint32_t i = *head_, n = t_[i] & ~kFree; *head_ = n > kPlaces ? kEnd : n; --*count_; return i; }
    void ToSpare(uint32_t i) { t_[i] = kEnd; at_[i] = (int)spare_.size(); spare_.push_back(i); }
    void FromSpare(uint32_t i) { const uint32_t last = spare_.back(); spare_[at_[i]] = last; at_[last] = at_[i]; at_[i] = -1; spare_.pop_back(); }
    void Next(bool known);                     // what comes next in the game's chain is one this kind of object may have
    bool Unlink(uint32_t i);                   // out of the game's chain
    bool GiveUp(uint32_t i);                   // by an object that was undone but is put aside, to be used again: it keeps its place
    uint32_t NextSerial() { const uint32_t s = *serial_; *serial_ = s + 1 >= 0x3FFFFFFF ? 0x10042 : s + 1; return s; }

    uint32_t *t_ = nullptr, *head_ = nullptr, *count_ = nullptr, *serial_ = nullptr;
    uint32_t none_ = kEnd;                     // a place nobody gets: what an object that has lent its own points to
    std::vector<uint32_t> spare_;              // places that are lent and not in use now; never in the game's chain, so only known objects get them
    std::vector<int> at_;                      // where in spare_
    std::vector<uint16_t> owners_;             // how many thrown away objects want this place back
    std::unordered_map<uint8_t*, Place> lent_;
    std::unordered_map<uint8_t*, uint32_t> waiting_;                            // thrown away, not lent yet: the save it was at
    std::deque<std::pair<uint8_t*, uint32_t>> queue_;                           // the same in order; an entry that is not in waiting_ any more is over
    uint32_t saves_ = 0;
    int clashes_ = 0, stale_ = 0;
};

}
