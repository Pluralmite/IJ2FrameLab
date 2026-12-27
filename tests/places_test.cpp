// The game's side is played by a small copy: objects with a place, saves that remember what was made and thrown away, going back.
#include "../src/places.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
using namespace places;
static int passed = 0, failed = 0;
static void Check(bool ok, const char* what) { if (ok) ++passed; else { ++failed; printf("FAILED: %s\n", what); } }

struct Obj { uint64_t vt; uint32_t place; uint32_t flags; bool known, dead; int id; bool again = false; };   // again: of a kind that is put aside when it is undone, to be used again
struct Slot { std::vector<Obj*> made, gone; std::map<int, std::pair<uint32_t, uint32_t>> alive; };   // alive: id -> place, serial

struct Game {
    uint32_t table[kPlaces], head, count, serial = 0x10042;
    Book book; bool use; int nextId = 1; int without = 0;
    std::set<Obj*> live;                      // known ones
    std::set<Obj*> others;                    // unknown ones
    std::map<int, uint32_t> otherSerial;
    std::vector<Obj*> made, gone;             // since the last save
    std::deque<Slot> slots;                   // newest first
    std::vector<Obj*> aside;
    void Clear() { for (Obj* o : aside) Delete(o); aside.clear(); }
    explicit Game(bool u) : use(u) {
        for (uint32_t i = 0; i < kPlaces; ++i) table[i] = i + 1 < kPlaces ? (i + 1) | kFree : kEnd;
        table[0] = 1; head = 1; count = kPlaces - 1;          // place 0 is no place
        if (use) book.Init(table, &head, &count, &serial);
    }
    Obj* Make(bool known) {
        if (known && !aside.empty() && rand() % 2) {            // one that was put aside
            Obj* o = aside.back(); aside.pop_back();
            book.Revived((uint8_t*)o); table[o->place] &= ~kGone; o->id = nextId++; o->dead = false; live.insert(o); made.push_back(o); return o;
        }
        Obj* o = new Obj{0, 0, 0, known, false, nextId++};
        o->again = known && o->id % 3 == 0;
        book.Making((uint8_t*)o, known);
        if (head >= kPlaces) { o->place = 0; ++without; }
        else { const uint32_t i = head; uint32_t n = table[i] & ~kFree; head = n > kPlaces ? kEnd : n; table[i] = serial++; --count; o->place = i; }
        if (known) { live.insert(o); made.push_back(o); } else { others.insert(o); otherSerial[o->id] = table[o->place]; }
        return o;
    }
    void Delete(Obj* o) {
        book.Final((uint8_t*)o);
        table[o->place] |= kGone;
        if (!(table[o->place] & kFree)) { table[o->place] = head < kPlaces ? head | kFree : kEnd; ++count; head = o->place; }
        delete o;
    }
    void Destroy(Obj* o) {
        if (!o->known) { others.erase(o); otherSerial.erase(o->id); Delete(o); return; }
        live.erase(o);
        for (size_t i = 0; i < made.size(); ++i) if (made[i] == o) { made.erase(made.begin() + i); Delete(o); return; }
        book.Retired((uint8_t*)o); table[o->place] |= kGone; o->dead = true; gone.push_back(o);
    }
    void Save(bool lend, size_t keep) {
        Slot s; s.made.swap(made); s.gone.swap(gone);
        for (Obj* o : live) s.alive[o->id] = {o->place, table[o->place]};
        slots.push_front(std::move(s));
        while (slots.size() > keep) DropOldest();
        book.Saved(lend);
    }
    void DropOldest() { for (Obj* o : slots.back().gone) Delete(o); slots.pop_back(); }
    bool Back(int n, bool clear = true) {     // to the save n before the newest
        Clear();
        Save(true, 1u << 30);
        ++n;
        for (int k = 0; k < n; ++k) {
            Slot s = std::move(slots.front()); slots.pop_front();
            for (Obj* o : s.made) { live.erase(o); if (!o->again) Delete(o); else { book.Retired((uint8_t*)o); table[o->place] |= kGone; o->dead = true; aside.push_back(o); } }
            for (Obj* o : s.gone) { book.Revived((uint8_t*)o); table[o->place] &= ~kGone; o->dead = false; live.insert(o); }
        }
        if (clear) Clear();
        const auto& want = slots.front().alive;
        if (want.size() != live.size()) return false;
        for (Obj* o : live) { const auto it = want.find(o->id); if (it == want.end() || it->second.first != o->place || it->second.second != table[o->place]) return false; }
        return true;
    }
    bool Sound() {                            // nobody shares a place, the chain is whole
        std::set<uint32_t> used;
        for (Obj* o : live) if (o->place && (!used.insert(o->place).second || (table[o->place] & (kFree | kGone)))) return false;
        for (Obj* o : others) if (o->place && (!used.insert(o->place).second || table[o->place] != otherSerial[o->id])) return false;
        uint32_t n = 0;
        for (uint32_t i = head; i < kPlaces; i = table[i] == kEnd ? kEnd : table[i] & ~kFree) { if (!(table[i] & kFree) || used.count(i) || ++n > kPlaces) return false; }
        return n == count;
    }
};
static Obj* Any(std::set<Obj*>& s) { auto it = s.begin(); std::advance(it, rand() % s.size()); return *it; }
static void Play(Game& g, int frames, bool lend, size_t keep = 1u << 30) {
    for (int f = 0; f < frames; ++f) {
        for (int k = rand() % 8; k-- > 0;) g.Make(true);
        while (g.live.size() > 300) g.Destroy(Any(g.live));
        if (rand() % 3 == 0) g.Make(false);
        while (g.others.size() > 100) g.Destroy(Any(g.others));
        if (f % 4 == 0) g.Save(lend, keep);
    }
}

int main() {
    srand(7);
    { Game g(false); Play(g, 9000, false); Check(g.without > 0, "without lending the places run out"); }
    { Game g(true); Play(g, 9000, true); Check(!g.without, "a whole fight fits"); Check(g.Sound(), "sound after a whole fight"); Check(g.count > 4000, "most places stay free");
      Check(g.Back(0), "back to the newest save"); Check(g.Back(5), "a little back"); Check(g.Back(1000), "far back"); Check(g.Sound(), "sound after going back");
      Play(g, 3000, true); Check(!g.without && g.Sound(), "and on from there"); Check(g.Back((int)g.slots.size() - 1), "back to the first save"); Check(g.Sound(), "sound at the first save"); Check(!g.book.Clashes(), "every place was free when it was wanted back"); }
    { Game g(true); bool ok = true; for (int i = 0; i < 300 && ok; ++i) { Play(g, 40 + rand() % 200, true); const int n = rand() % 40; if ((int)g.slots.size() > n + 1) ok = g.Back(n); ok = ok && g.Sound(); }
      Check(ok, "back and on again, many times"); Check(!g.without, "none without a place"); Check(!g.book.Clashes(), "no clash"); }
    { Game g(true); bool ok = true; for (int i = 0; i < 300 && ok; ++i) { Play(g, 40 + rand() % 200, true); const int n = rand() % 40; if ((int)g.slots.size() > n + 1) ok = g.Back(n, false); ok = ok && g.Sound(); }
      Check(ok, "the same with some that are used again"); Check(!g.without, "none without a place then"); }
    { Game g(true); Play(g, 6000, true); const uint32_t free = g.count; while (g.slots.size() > 9) g.DropOldest(); Check(g.Sound(), "sound after most saves are gone"); Check(g.count >= free, "the places are the game's again");
      Play(g, 400, false, 9); Check(!g.book.Lent() && !g.book.Spare(), "nothing lent some time later"); Check(g.Sound() && g.count > 5400, "all places back but one"); }
    { Game g(true); Obj* o = g.Make(true); const uint32_t was = o->place; g.Save(true, 100); g.Destroy(o); for (int k = 0; k < 12; ++k) g.Save(true, 100);
      Check(g.book.Lent() == 1 && o->place != was, "it lends its place"); for (auto& x : g.slots) x.gone.clear();   // it went with another one, and its memory is used again
      g.book.Making((uint8_t*)o, true); Check(!g.book.Lent() && !g.book.Spare() && g.book.Stale() == 1 && g.head == was, "its place is free then"); }
    { Game g(true); Play(g, 3000, true); while (g.slots.size() > 300) g.DropOldest(); Check(g.Sound(), "the oldest saves can go"); Play(g, 1000, true); Check(g.Back(400) && g.Sound(), "back after the oldest are gone"); }
    { Game g(true); Obj* o = g.Make(true); g.Save(true, 100); g.Destroy(o); for (int k = 0; k < 12; ++k) g.Save(true, 100);   // back while another has its place
      Check(g.book.Lent() == 1, "it has lent its place"); Obj* n = g.Make(true); const uint32_t was = n->place;
      g.book.Revived((uint8_t*)o); g.table[o->place] &= ~kGone; g.live.insert(o); for (auto& x : g.slots) x.gone.clear();
      Check(g.book.Clashes() == 1 && o->place != was && n->place == was, "it gets a new place then"); Check(g.Sound(), "sound after that"); }
    { Game g(true); Play(g, 3000, true); const uint32_t free = g.count; g.book.Close(); g.use = false; Check(g.Sound() && g.count > free, "sound when we go"); Play(g, 200, false, 9); while (g.slots.size() > 9) g.DropOldest(); Check(g.Sound() && g.count > 5400, "and the game goes on alone"); }
    printf("%d passed, %d failed\n", passed, failed);
    return failed != 0;
}
