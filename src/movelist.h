// IJ2FrameLab - the game's own move-list frame data (the numbers shown in the in-game move list),
// read from memory so measured moves can be checked against / labelled with the official values.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <cstdint>

namespace movelist {
struct Entry {
    std::string name;      // internal attack name, e.g. MN_ATTACK2TOWARDS_1_3
    int type = 0;          // 1 high, 2 mid, 3 low, 5 throw, 6 overhead
    float damage = 0, blockDamage = 0;   // fractions of total health
    int startup = 0, active = 0, recovery = 0, blockAdv = 0, hitAdv = 0, cancel = 0;
    int category = 1;      // 1 basic attacks / strings, 2 special moves (others: character power ...)
    int flags = 0;         // the header's flags (see ParseRecord)
    bool numbers = false;  // the frame data can be shown (false: the game gives none, or two versions differ)
};
bool ParseRecord(const int32_t* rec, Entry& e);       // 26 dwords from an entry's name pointer on; everything but the name
void Merge(std::map<std::string, Entry>& t, const Entry& e);
void RequestScan();                                   // start a background scan (no-op if one is running)
bool Scanning();
int Generation();                                     // bumps after every finished scan
std::map<std::string, Entry> Table();                 // name -> entry (all characters currently loaded)
const char* TypeName(int t);
// fight-pad notation for a move-list name: ATTACK3AWAY -> B3, ATTACK1AWAY_1_3UP -> B1,1,U3, AIR_ATTACK2 -> J2
std::string Notation(const std::string& name);
}
